#!/usr/bin/env python3
"""
IrineCore — Server Crash Watchdog & Discord Webhook Reporter
=============================================================
Continuously monitors all 7 native Linux IrineCore server daemons (and optional
Docker infrastructure containers `irine-database` / `irine-webserver`).

When a server process terminates unexpectedly while its PID file still exists
(and no planned stop marker `.stopping` is present), this watchdog:
  1. Collects complete crash diagnostics:
     - Signal / fatal backtrace extraction + optional addr2line symbolization
     - Kernel segfault / OOM-killer inspection (dmesg / journalctl)
     - Full tail of stdout/stderr log (env/dist/logs/<Server>.log)
     - Full tail of structured server log (env/dist/log/<ShortName>_*.log)
     - System memory, CPU load, disk, and remaining cluster status
  2. Saves an archival report under env/dist/logs/crashes/<Server>_<timestamp>.log
  3. Optionally auto-restarts the crashed daemon (with crash-loop protection)
  4. Posts a rich Discord Embed summary + attaches the complete crash log file
     to the configured Discord webhook URL.

Configuration (via environment variables or --env-file):
  IRINE_DISCORD_WEBHOOK_URL   Discord webhook URL (required to send alerts)
  IRINE_CRASH_AUTO_RESTART    1 = auto-restart crashed daemon (default: 1), 0 = alert only
  IRINE_CRASH_HOST_LABEL      Display label for host/domain (default: hostname / IRINE_PUBLIC_IP)
  IRINE_CRASH_POLL_SEC        Poll interval in seconds (default: 2)
  IRINE_CRASH_MONITOR_DOCKER  1 = also alert if irine-database/irine-webserver dies (default: 1)

Usage:
  python3 deploy/linux/crash-monitor.py --daemon --env-file /etc/irinecore-discord.env
  python3 deploy/linux/crash-monitor.py --test   --env-file /etc/irinecore-discord.env
"""

import argparse
import datetime
import glob
import json
import os
import re
import signal
import socket
import subprocess
import sys
import time
from pathlib import Path
from typing import Dict, List, Optional, Tuple

SERVERS = [
    ("DNLogServer64", "LogServer"),
    ("DNDBServer64", "DBServer"),
    ("DNCashServer64", "CashServer"),
    ("DNMasterServer64", "MasterServer"),
    ("DNLoginServer64", "LoginServer"),
    ("DNVillageServer64", "VillageServer"),
    ("DNGameServer64", "GameServer"),
]

DOCKER_INFRA = ["irine-database", "irine-webserver"]

SIGNAL_NAMES = {
    4: "SIGILL (Illegal Instruction)",
    6: "SIGABRT (Abort / Assertion Failure)",
    7: "SIGBUS (Bus Error)",
    8: "SIGFPE (Floating-Point Exception)",
    9: "SIGKILL (Killed / Possible OOM)",
    11: "SIGSEGV (Segmentation Fault)",
    13: "SIGPIPE (Broken Pipe)",
    15: "SIGTERM (Terminated)",
}

MAX_ATTACHMENT_BYTES = 7 * 1024 * 1024  # Safely under Discord's 8-10 MB limit
MAX_RESTARTS_WINDOW_SEC = 300
MAX_RESTARTS_PER_WINDOW = 3


def load_env_file(path: Path) -> None:
    if not path or not path.is_file():
        return
    for raw in path.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, val = line.split("=", 1)
        key = key.strip()
        val = val.strip().strip('"').strip("'")
        if key and key not in os.environ:
            os.environ[key] = val


def is_pid_alive(pid: int) -> bool:
    if pid <= 0:
        return False
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False
    except PermissionError:
        return True


def run_cmd(cmd: List[str], timeout: int = 8) -> str:
    try:
        res = subprocess.run(
            cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=timeout,
            check=False,
        )
        return res.stdout.strip()
    except Exception as exc:
        return f"(command failed: {exc})"


def tail_file(path: Path, max_lines: int = 250, max_bytes: int = 256 * 1024) -> str:
    if not path.is_file():
        return "(file not found)"
    try:
        size = path.stat().st_size
        with path.open("rb") as fh:
            if size > max_bytes:
                fh.seek(size - max_bytes)
            data = fh.read()
        text = data.decode("utf-8", errors="replace")
        lines = text.splitlines()
        if len(lines) > max_lines:
            lines = lines[-max_lines:]
        return "\n".join(lines)
    except Exception as exc:
        return f"(failed reading {path}: {exc})"


def find_latest_structured_log(dist_dir: Path, short_name: str) -> Optional[Path]:
    candidates: List[Path] = []
    for log_sub in ("log", "Log", "logs"):
        d = dist_dir / log_sub
        if d.is_dir():
            for p in d.glob(f"{short_name}_*.log"):
                if p.is_file():
                    candidates.append(p)
    if not candidates:
        return None
    candidates.sort(key=lambda p: p.stat().st_mtime, reverse=True)
    return candidates[0]


def extract_signal_and_backtrace(
    stdout_tail: str, binary_path: Path, struct_tail: str = ""
) -> Tuple[str, str]:
    """Extract `[IrineCore] Fatal signal ...` backtrace and symbolize offsets if addr2line is installed."""
    lines = stdout_tail.splitlines()
    sig_idx = -1
    sig_num: Optional[int] = None
    for i in range(len(lines) - 1, -1, -1):
        m = re.search(r"\[IrineCore\] Fatal signal (\d+) received", lines[i])
        if m:
            sig_idx = i
            sig_num = int(m.group(1))
            break

    if sig_idx == -1:
        # Check stdout and structured log for assertion failure or fatal/error lines
        keywords = ("[Assert]", "Assertion", "terminate called", "Fatal", "[FATAL]", "[ERROR]", "Exception")
        assert_lines = [ln for ln in lines[-50:] if any(k in ln for k in keywords)]
        struct_lines = struct_tail.splitlines() if struct_tail else []
        struct_errs = [ln for ln in struct_lines[-80:] if any(k in ln for k in keywords)]
        reason = "Unexpected process termination (no fatal signal banner in log)"
        combined = assert_lines[-10:] + struct_errs[-10:]
        if combined:
            snippet = "\n".join(combined[-15:])
        elif struct_lines:
            snippet = "\n".join(struct_lines[-15:])
        else:
            snippet = "\n".join(lines[-15:])
        return reason, snippet

    bt_lines = lines[sig_idx : min(len(lines), sig_idx + 40)]
    sig_label = SIGNAL_NAMES.get(sig_num, f"Signal {sig_num}")
    reason = f"Fatal {sig_label}"

    # Attempt optional addr2line symbolization for binary frames (+0xOFFSET)
    symbolized: List[str] = []
    offsets: List[str] = []
    frame_re = re.compile(rf"{re.escape(binary_path.name)}\(\+(0x[0-9a-fA-F]+)\)")
    for ln in bt_lines:
        m = frame_re.search(ln)
        if m:
            offsets.append(m.group(1))
    if offsets and binary_path.is_file():
        out = run_cmd(["addr2line", "-e", str(binary_path), "-f", "-C", "-i"] + offsets, timeout=5)
        if out and "command failed" not in out and any(
            ln.strip() and not ln.strip().startswith("??") for ln in out.splitlines()
        ):
            symbolized.append("--- Symbolized Frames (addr2line) ---")
            symbolized.append(out)

    snippet = "\n".join(bt_lines[:20])
    if symbolized:
        snippet += "\n" + "\n".join(symbolized)
    return reason, snippet


def check_kernel_crash_lines(server_name: str, dead_pid: int) -> str:
    """Inspect kernel logs for OOM killer or segfault records matching this server/PID."""
    out = run_cmd(["dmesg", "-T"], timeout=5)
    if not out or "command failed" in out or "Operation not permitted" in out:
        out = run_cmd(["journalctl", "-k", "-n", "120", "--no-pager"], timeout=5)
    if not out:
        return "(no kernel crash messages available)"
    matched = []
    short = server_name[:15]  # Linux comm is truncated to 15 chars (e.g. DNVillageServer)
    for ln in out.splitlines():
        if (
            str(dead_pid) in ln
            or short in ln
            or "Out of memory" in ln
            or "Killed process" in ln
            or "segfault" in ln
        ):
            matched.append(ln)
    return "\n".join(matched[-20:]) if matched else "(no matching kernel segfault/OOM entries)"


def get_cluster_summary(dist_dir: Path) -> Tuple[int, str]:
    pid_dir = dist_dir / "run"
    running = 0
    rows = []
    for srv, _ in SERVERS:
        pf = pid_dir / f"{srv}.pid"
        pid = 0
        alive = False
        if pf.is_file():
            try:
                pid = int(pf.read_text(encoding="utf-8").strip())
                alive = is_pid_alive(pid)
            except Exception:
                pass
        if alive:
            running += 1
            rows.append(f"{srv}: RUNNING (PID {pid})")
        else:
            rows.append(f"{srv}: DOWN (stale PID {pid})" if pid else f"{srv}: STOPPED")
    return running, "\n".join(rows)


def restart_single_server(root_dir: Path, dist_dir: Path, srv: str) -> Tuple[bool, str]:
    """Restart a single crashed server binary using the same environment as deploy/linux/start.sh."""
    binary = dist_dir / srv
    if not binary.is_file():
        return False, f"Binary missing: {binary}"

    pid_dir = dist_dir / "run"
    log_dir = dist_dir / "logs"
    pid_dir.mkdir(parents=True, exist_ok=True)
    log_dir.mkdir(parents=True, exist_ok=True)

    env = os.environ.copy()
    env["ODBCINI"] = str(dist_dir / "config" / "odbc.ini")
    old_ld = env.get("LD_LIBRARY_PATH", "")
    env["LD_LIBRARY_PATH"] = f"{dist_dir}:{old_ld}" if old_ld else str(dist_dir)

    # Load IRINE_PUBLIC_IP / IRINE_PRIVATE_IP from repo .env if present
    repo_env = root_dir / ".env"
    if repo_env.is_file():
        for raw in repo_env.read_text(encoding="utf-8", errors="replace").splitlines():
            line = raw.strip()
            if line.startswith("IRINE_PUBLIC_IP=") and not env.get("IRINE_PUBLIC_IP"):
                env["IRINE_PUBLIC_IP"] = line.split("=", 1)[1].strip().strip('"').strip("'")
            elif line.startswith("IRINE_PRIVATE_IP=") and not env.get("IRINE_PRIVATE_IP"):
                env["IRINE_PRIVATE_IP"] = line.split("=", 1)[1].strip().strip('"').strip("'")

    log_file = log_dir / f"{srv}.log"
    pid_file = pid_dir / f"{srv}.pid"
    try:
        with log_file.open("ab") as lf:
            lf.write(
                f"\n[IrineCore][CrashMonitor] Auto-restarting {srv} at "
                f"{datetime.datetime.now(datetime.timezone.utc).isoformat()}...\n".encode("utf-8")
            )
            proc = subprocess.Popen(
                [str(binary)],
                cwd=str(dist_dir),
                env=env,
                stdin=subprocess.DEVNULL,
                stdout=lf,
                stderr=subprocess.STDOUT,
                start_new_session=True,
            )
        pid_file.write_text(f"{proc.pid}\n", encoding="utf-8")
        time.sleep(2.0)
        if is_pid_alive(proc.pid):
            return True, f"Auto-restarted cleanly (new PID {proc.pid})"
        return False, f"Process exited immediately after restart (PID {proc.pid})"
    except Exception as exc:
        return False, f"Auto-restart failed: {exc}"


def send_discord_webhook(
    webhook_url: str,
    title: str,
    description: str,
    color: int,
    fields: List[Dict[str, object]],
    attachment_path: Optional[Path] = None,
    username: str = "IrineCore Crash Monitor",
) -> Tuple[bool, str]:
    """Post a rich Discord embed + optional attached crash log file via curl multipart/form-data."""
    if not webhook_url:
        return False, "IRINE_DISCORD_WEBHOOK_URL is empty"

    embed = {
        "title": title[:256],
        "description": description[:4000],
        "color": color,
        "fields": fields[:25],
        "timestamp": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "footer": {"text": "IrineCore Linux Server Crash Watchdog"},
    }
    payload = {
        "username": username,
        "embeds": [embed],
    }

    cmd = [
        "curl",
        "-sS",
        "-w",
        "\nHTTP_STATUS:%{http_code}",
        "-X",
        "POST",
        "--max-time",
        "25",
    ]
    if attachment_path and attachment_path.is_file():
        cmd += ["--form-string", f"payload_json={json.dumps(payload)}"]
        cmd += ["-F", f"files[0]=@{attachment_path};type=text/plain"]
    else:
        cmd += ["-H", "Content-Type: application/json", "-d", json.dumps(payload)]
    cmd.append(webhook_url)

    out = run_cmd(cmd, timeout=30)
    m = re.search(r"HTTP_STATUS:(\d+)", out)
    status = int(m.group(1)) if m else 0
    if 200 <= status < 300:
        return True, f"Discord HTTP {status}"
    return False, f"Discord HTTP {status}: {out[:300]}"


def build_crash_report_file(
    report_path: Path,
    server_name: str,
    dead_pid: int,
    host_label: str,
    reason: str,
    bt_snippet: str,
    kernel_lines: str,
    cluster_rows: str,
    restart_note: str,
    stdout_tail: str,
    struct_log_path: Optional[Path],
    struct_tail: str,
) -> Path:
    now_utc = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")
    now_local = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S %Z")
    mem_info = run_cmd(["free", "-h"], timeout=5)
    uptime_info = run_cmd(["uptime"], timeout=5)
    disk_info = run_cmd(["df", "-h", "/"], timeout=5)

    sections = [
        "=============================================================================",
        f"IRINECORE SERVER CRASH REPORT — {server_name}",
        "=============================================================================",
        f"Host / Domain : {host_label}",
        f"Server Binary : {server_name}",
        f"Dead PID      : {dead_pid}",
        f"Time (UTC)    : {now_utc}",
        f"Time (Local)  : {now_local}",
        f"Crash Reason  : {reason}",
        f"Auto-Restart  : {restart_note}",
        "",
        "--- 1. BACKTRACE / FATAL SUMMARY ---",
        bt_snippet or "(none)",
        "",
        "--- 2. KERNEL / OOM LOGS (dmesg / journalctl) ---",
        kernel_lines or "(none)",
        "",
        "--- 3. CLUSTER STATUS ---",
        cluster_rows,
        "",
        "--- 4. SYSTEM RESOURCES ---",
        uptime_info,
        mem_info,
        disk_info,
        "",
        f"--- 5. STDOUT / STDERR LOG TAIL (logs/{server_name}.log) ---",
        stdout_tail,
        "",
        f"--- 6. STRUCTURED SERVER LOG TAIL ({struct_log_path.name if struct_log_path else 'none'}) ---",
        struct_tail,
        "",
    ]
    full_text = "\n".join(sections).encode("utf-8", errors="replace")
    if len(full_text) > MAX_ATTACHMENT_BYTES:
        full_text = full_text[-MAX_ATTACHMENT_BYTES:]
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_bytes(full_text)
    return report_path


def get_host_label() -> str:
    label = os.environ.get("IRINE_CRASH_HOST_LABEL", "").strip()
    if label:
        return label
    pub_ip = os.environ.get("IRINE_PUBLIC_IP", "").strip()
    host = socket.gethostname()
    return f"{host} ({pub_ip})" if pub_ip else host


def handle_server_crash(
    root_dir: Path,
    dist_dir: Path,
    srv: str,
    short_name: str,
    dead_pid: int,
    webhook_url: str,
    auto_restart: bool,
    restart_history: Dict[str, List[float]],
    is_test: bool = False,
) -> Tuple[bool, str]:
    stdout_log = dist_dir / "logs" / f"{srv}.log"
    stdout_tail = tail_file(stdout_log, max_lines=500, max_bytes=512 * 1024)
    struct_log = find_latest_structured_log(dist_dir, short_name)
    struct_tail = (
        tail_file(struct_log, max_lines=500, max_bytes=512 * 1024)
        if struct_log
        else "(no structured log found)"
    )

    if is_test:
        reason = "Manual test alert (simulated report — server is healthy)"
        bt_snippet = "\n".join(stdout_tail.splitlines()[-12:]) if stdout_tail else "(healthy)"
        kernel_lines = "(test alert — no crash occurred)"
        restart_note = "Skipped (test mode)"
    else:
        reason, bt_snippet = extract_signal_and_backtrace(stdout_tail, dist_dir / srv, struct_tail)
        kernel_lines = check_kernel_crash_lines(srv, dead_pid)
        if "Killed process" in kernel_lines and str(dead_pid) in kernel_lines:
            reason = f"OOM-Killed by Linux Kernel (SIGKILL / Out of Memory) — {reason}"

        if auto_restart:
            now = time.time()
            hist = [t for t in restart_history.get(srv, []) if now - t < MAX_RESTARTS_WINDOW_SEC]
            if len(hist) >= MAX_RESTARTS_PER_WINDOW:
                restart_note = (
                    f"Paused (crash loop: {len(hist)} restarts in last {MAX_RESTARTS_WINDOW_SEC}s; "
                    "manual intervention required)"
                )
                # Remove stale pidfile so we don't spam Discord every 2 seconds
                (dist_dir / "run" / f"{srv}.pid").unlink(missing_ok=True)
            else:
                hist.append(now)
                restart_history[srv] = hist
                ok_rs, rs_msg = restart_single_server(root_dir, dist_dir, srv)
                restart_note = rs_msg
                if not ok_rs:
                    (dist_dir / "run" / f"{srv}.pid").unlink(missing_ok=True)
        else:
            restart_note = "Disabled (IRINE_CRASH_AUTO_RESTART=0)"
            (dist_dir / "run" / f"{srv}.pid").unlink(missing_ok=True)

    running_cnt, cluster_rows = get_cluster_summary(dist_dir)
    host_label = get_host_label()
    ts_slug = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%d_%H%M%SZ")
    report_file = dist_dir / "logs" / "crashes" / f"{srv}_{ts_slug}_pid{dead_pid}.log"

    build_crash_report_file(
        report_path=report_file,
        server_name=srv,
        dead_pid=dead_pid,
        host_label=host_label,
        reason=reason,
        bt_snippet=bt_snippet,
        kernel_lines=kernel_lines,
        cluster_rows=cluster_rows,
        restart_note=restart_note,
        stdout_tail=stdout_tail,
        struct_log_path=struct_log,
        struct_tail=struct_tail,
    )

    mem_line = run_cmd(["free", "-m"], timeout=5)
    mem_summary = "N/A"
    for ln in mem_line.splitlines():
        if ln.startswith("Mem:"):
            parts = ln.split()
            if len(parts) >= 4:
                mem_summary = f"{parts[2]} MB used / {parts[1]} MB total ({parts[6] if len(parts) >= 7 else parts[3]} MB avail)"

    bt_preview = bt_snippet.strip()
    if len(bt_preview) > 950:
        bt_preview = bt_preview[:940] + "\n... (see attached full .log)"

    if is_test:
        title = f"[TEST] IrineCore Crash Monitor Active — {srv}"
        desc = (
            f"Live verification test from **{host_label}**. "
            f"Complete crash reports and attached server log bundles will be delivered here automatically whenever any daemon crashes.\n\n"
            f"**Recent `{srv}` Log Preview:**\n```\n{bt_preview or '(empty)'}\n```"
        )
        color = 0x2ECC71
    else:
        title = f"CRASH ALERT: {srv} terminated unexpectedly"
        desc = (
            f"**{srv}** (PID `{dead_pid}`) crashed on **{host_label}**.\n"
            f"Full diagnostic log bundle attached as `{report_file.name}`.\n\n"
            f"**Backtrace / Fatal Output:**\n```\n{bt_preview or '(no output captured)'}\n```"
        )
        color = 0xE74C3C

    fields = [
        {"name": "Server", "value": f"`{srv}`", "inline": True},
        {"name": "PID", "value": f"`{dead_pid}`", "inline": True},
        {"name": "Cluster Status", "value": f"**{running_cnt}/7** running", "inline": True},
        {"name": "Reason / Signal", "value": reason[:1024], "inline": False},
        {"name": "Auto-Restart", "value": restart_note[:1024], "inline": False},
        {"name": "Host / RAM", "value": f"`{host_label}` | {mem_summary}", "inline": False},
    ]

    ok, msg = send_discord_webhook(
        webhook_url=webhook_url,
        title=title,
        description=desc,
        color=color,
        fields=fields,
        attachment_path=report_file,
    )
    print(f"[CrashMonitor] {srv} (PID {dead_pid}) -> {msg} (saved: {report_file})", flush=True)
    return ok, msg


def check_docker_infra(
    dist_dir: Path,
    webhook_url: str,
    docker_alerted: Dict[str, bool],
) -> None:
    if os.environ.get("IRINE_CRASH_MONITOR_DOCKER", "1") == "0":
        return
    for cname in DOCKER_INFRA:
        state = run_cmd(["docker", "inspect", "-f", "{{.State.Status}}", cname], timeout=5)
        if not state or "No such object" in state or "command failed" in state:
            continue
        if state == "running":
            docker_alerted[cname] = False
            continue
        if docker_alerted.get(cname):
            continue
        docker_alerted[cname] = True
        logs = run_cmd(["docker", "logs", "--tail", "250", cname], timeout=8)
        ts_slug = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%d_%H%M%SZ")
        report_file = dist_dir / "logs" / "crashes" / f"{cname}_{ts_slug}.log"
        report_file.parent.mkdir(parents=True, exist_ok=True)
        report_file.write_text(
            f"Docker Container Alert: {cname}\nStatus: {state}\nHost: {get_host_label()}\n\n--- docker logs --tail 250 ---\n{logs}\n",
            encoding="utf-8",
            errors="replace",
        )
        preview = "\n".join(logs.splitlines()[-15:])[:900]
        send_discord_webhook(
            webhook_url=webhook_url,
            title=f"INFRA ALERT: Docker container {cname} is {state}",
            description=f"Container **`{cname}`** on **{get_host_label()}** is no longer running (`{state}`).\n```\n{preview}\n```",
            color=0xE67E22,
            fields=[
                {"name": "Container", "value": f"`{cname}`", "inline": True},
                {"name": "State", "value": f"`{state}`", "inline": True},
                {"name": "Host", "value": f"`{get_host_label()}`", "inline": True},
            ],
            attachment_path=report_file,
        )


def poll_once(
    root_dir: Path,
    dist_dir: Path,
    webhook_url: str,
    auto_restart: bool,
    restart_history: Dict[str, List[float]],
    docker_alerted: Dict[str, bool],
) -> int:
    pid_dir = dist_dir / "run"
    if (pid_dir / ".stopping").exists():
        return 0

    crashes = 0
    for srv, short_name in SERVERS:
        pid_file = pid_dir / f"{srv}.pid"
        if not pid_file.is_file():
            continue
        try:
            pid = int(pid_file.read_text(encoding="utf-8").strip())
        except Exception:
            continue
        if is_pid_alive(pid):
            continue
        # Double-check planned stop didn't begin between reads
        if (pid_dir / ".stopping").exists() or not pid_file.is_file():
            continue
        crashes += 1
        handle_server_crash(
            root_dir=root_dir,
            dist_dir=dist_dir,
            srv=srv,
            short_name=short_name,
            dead_pid=pid,
            webhook_url=webhook_url,
            auto_restart=auto_restart,
            restart_history=restart_history,
            is_test=False,
        )

    check_docker_infra(dist_dir, webhook_url, docker_alerted)
    return crashes


def main() -> int:
    parser = argparse.ArgumentParser(description="IrineCore Server Crash Watchdog & Discord Reporter")
    parser.add_argument("--root", default=str(Path(__file__).resolve().parents[2]), help="IrineCore repo root")
    parser.add_argument("--dist", default="", help="Override env/dist path")
    parser.add_argument("--env-file", default="", help="Optional env file containing IRINE_DISCORD_WEBHOOK_URL")
    parser.add_argument("--daemon", action="store_true", help="Run continuously as a watchdog daemon")
    parser.add_argument("--check-once", action="store_true", help="Run one crash check pass and exit")
    parser.add_argument("--test", action="store_true", help="Send a live verification alert + log file to Discord")
    parser.add_argument("--server", default="DNGameServer64", help="Server name for --test mode")
    args = parser.parse_args()

    root_dir = Path(args.root).resolve()
    dist_dir = Path(args.dist).resolve() if args.dist else (root_dir / "env" / "dist")

    if args.env_file:
        load_env_file(Path(args.env_file))
    load_env_file(root_dir / ".env")

    webhook_url = os.environ.get("IRINE_DISCORD_WEBHOOK_URL", "").strip()
    auto_restart = os.environ.get("IRINE_CRASH_AUTO_RESTART", "1").strip() != "0"
    poll_sec = max(1.0, float(os.environ.get("IRINE_CRASH_POLL_SEC", "2")))

    if not webhook_url:
        print("[CrashMonitor][ERROR] IRINE_DISCORD_WEBHOOK_URL is not set.", file=sys.stderr)
        return 1

    restart_history: Dict[str, List[float]] = {}
    docker_alerted: Dict[str, bool] = {}

    if args.test:
        short_map = dict(SERVERS)
        short_name = short_map.get(args.server, "GameServer")
        pid_file = dist_dir / "run" / f"{args.server}.pid"
        cur_pid = 0
        if pid_file.is_file():
            try:
                cur_pid = int(pid_file.read_text(encoding="utf-8").strip())
            except Exception:
                pass
        ok, msg = handle_server_crash(
            root_dir=root_dir,
            dist_dir=dist_dir,
            srv=args.server,
            short_name=short_name,
            dead_pid=cur_pid,
            webhook_url=webhook_url,
            auto_restart=False,
            restart_history=restart_history,
            is_test=True,
        )
        return 0 if ok else 1

    if args.check_once or not args.daemon:
        poll_once(root_dir, dist_dir, webhook_url, auto_restart, restart_history, docker_alerted)
        return 0

    stop_flag = False

    def _on_stop(signum, _frame):
        nonlocal stop_flag
        stop_flag = True

    signal.signal(signal.SIGTERM, _on_stop)
    signal.signal(signal.SIGINT, _on_stop)

    print(
        f"[CrashMonitor] Started watching {dist_dir} (poll={poll_sec}s, auto_restart={auto_restart}, host={get_host_label()})",
        flush=True,
    )
    while not stop_flag:
        try:
            poll_once(root_dir, dist_dir, webhook_url, auto_restart, restart_history, docker_alerted)
        except Exception as exc:
            print(f"[CrashMonitor][WARN] Watchdog loop error: {exc}", file=sys.stderr, flush=True)
        time.sleep(poll_sec)

    print("[CrashMonitor] Stopped cleanly.", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
