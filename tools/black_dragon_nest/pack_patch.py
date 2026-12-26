"""Pack a staged Black Dragon Nest overlay into a v10 client .pak archive (with leading-backslash fix)
and optionally deploy server + client files into an isolated testserver directory.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, SCRIPT_DIR)
from fix_pak_paths import fix_pak_paths

SERVER_ONLY_PREFIXES = (
    os.path.normcase(os.path.join("resource", "script", "monsterai")) + os.sep,
    os.path.normcase(os.path.join("mapdata", "resource", "trigger")) + os.sep,
)
SERVER_ONLY_FILES = {
    os.path.normcase("_asset_manifest.json"),
    os.path.normcase(os.path.join("resource", "uistring", "uistring_server.xml")),
}
FORBIDDEN_BASENAMES = {
    "greenland_dungeon_stair.dds",
    "highlandgate01.dds",
}


def verify_pak(pak_path):
    with open(pak_path, "rb") as f:
        data = f.read()
    assert data.startswith(b"EyedentityGames Packing File"), "Invalid PAK header"
    _, count, offset = struct.unpack_from("<iiI", data, 256)
    assert offset + count * 316 == len(data), "Unexpected PAK footer"
    for i in range(count):
        pos = offset + i * 316
        name = bytes(data[pos:pos + 256]).split(b"\0")[0].decode("latin1")
        assert name.startswith("\\"), f"Missing leading backslash: {name}"
        assert os.path.basename(name).lower() not in FORBIDDEN_BASENAMES, f"Forbidden vanilla file in PAK: {name}"
    print(f"Verified PAK: {count} entries, {len(data):,} bytes, 100% leading backslash [OK]")


def parse_args():
    p = argparse.ArgumentParser(description="Pack Black Dragon Nest client .pak and optionally deploy to testserver.")
    p.add_argument("--staging", required=True, help="Staged Black Dragon Nest overlay directory")
    p.add_argument("--dnpacker", required=True, help="Path to dnpacker executable")
    p.add_argument("--out-pak", required=True, help="Output .pak archive path")
    p.add_argument("--deploy-gameres", default="", help="Optional target GameRes directory to copy staged server files")
    p.add_argument("--deploy-client", default="", help="Optional target client directory to copy output .pak")
    return p.parse_args()


def main():
    args = parse_args()
    with tempfile.TemporaryDirectory(prefix="bdn_client_pack_") as tmp_dir:
        client_count = 0
        for dp, _, fns in os.walk(args.staging):
            for fn in fns:
                src = os.path.join(dp, fn)
                rel = os.path.relpath(src, args.staging)
                rel_nc = os.path.normcase(rel)
                if rel_nc in SERVER_ONLY_FILES or any(rel_nc.startswith(p) for p in SERVER_ONLY_PREFIXES):
                    continue
                dst = os.path.join(tmp_dir, rel)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                shutil.copy2(src, dst)
                client_count += 1
        print(f"Prepared {client_count} client files for packing...")

        os.makedirs(os.path.dirname(os.path.abspath(args.out_pak)), exist_ok=True)
        if os.path.exists(args.out_pak):
            os.remove(args.out_pak)
        res = subprocess.run(
            [args.dnpacker, "pack", tmp_dir, args.out_pak, "--old"],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
        )
        if res.returncode != 0 or not os.path.exists(args.out_pak):
            print(res.stdout)
            print(res.stderr, file=sys.stderr)
            sys.exit(f"dnpacker pack failed (rc={res.returncode})")

        count, fixed = fix_pak_paths(args.out_pak)
        print(f"Fixed PAK paths: {count} files, {fixed} updated")
        verify_pak(args.out_pak)

    if args.deploy_gameres:
        copied = 0
        for dp, _, fns in os.walk(args.staging):
            for fn in fns:
                if fn == "_asset_manifest.json":
                    continue
                src = os.path.join(dp, fn)
                dst = os.path.join(args.deploy_gameres, os.path.relpath(src, args.staging))
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                shutil.copy2(src, dst)
                copied += 1
        print(f"Deployed {copied} files into {args.deploy_gameres}")

    if args.deploy_client:
        os.makedirs(args.deploy_client, exist_ok=True)
        dst_pak = os.path.join(args.deploy_client, os.path.basename(args.out_pak))
        shutil.copy2(args.out_pak, dst_pak)
        print(f"Deployed client patch: {dst_pak}")


if __name__ == "__main__":
    main()
