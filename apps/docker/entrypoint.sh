#!/usr/bin/env bash
# =============================================================================
# IrineCore — apps/docker/entrypoint.sh
# Container entrypoint launching the requested Dragon Nest server daemon from
# an isolated runtime directory so container-specific overrides (GameRes path,
# Docker service hostnames, PublicIp, DB host/credentials) never mutate mounted
# host env/dist/config/*.ini files.
# =============================================================================
set -euo pipefail

DIST_DIR="/irinecore/env/dist"
DEFAULTS_DIR="/irinecore/defaults"
RUN_DIR="/tmp/irine-run"
SERVER_BIN="${1:-DNLoginServer64}"
GAMERES_PATH="${IRINE_GAMERES_CONTAINER_PATH:-/irinecore/GameRes}"
LOG_MAX_MB="${IRINE_LOG_MAX_MB:-50}"

# Rotate daemon log on startup if it exceeds IRINE_LOG_MAX_MB (keeps 5 backups)
rotate_log_if_needed() {
    local log_file="$1"
    local max_bytes=$(( LOG_MAX_MB * 1024 * 1024 ))
    if [[ -f "${log_file}" ]]; then
        local sz
        sz="$(wc -c < "${log_file}" 2>/dev/null || echo 0)"
        if (( sz >= max_bytes )); then
            for i in 4 3 2 1; do
                [[ -f "${log_file}.${i}" ]] && mv -f "${log_file}.${i}" "${log_file}.$((i + 1))"
            done
            mv -f "${log_file}" "${log_file}.1"
        fi
    fi
}

# Copy text config while stripping Windows CRLF line endings so files edited on
# Windows Docker Desktop hosts never break Linux INI or ODBC parsers.
copy_lf() {
    tr -d '\r' < "$1" > "$2"
}

# Auto-seed missing default config/module/systems files into host bind mounts
# (critical on fresh Linux/Windows clones where ./env/dist/* starts empty).
for subdir in config module systems; do
    mkdir -p "${DIST_DIR}/${subdir}" 2>/dev/null || true
    if [[ -d "${DEFAULTS_DIR}/${subdir}" && -w "${DIST_DIR}/${subdir}" ]]; then
        for src in "${DEFAULTS_DIR}/${subdir}"/*; do
            [[ -e "${src}" ]] || continue
            base="$(basename "${src}")"
            if [[ ! -e "${DIST_DIR}/${subdir}/${base}" ]]; then
                cp -r "${src}" "${DIST_DIR}/${subdir}/${base}" 2>/dev/null || true
            fi
        done
    fi
done

# Build a clean per-container runtime workspace that mirrors env/dist while
# keeping INI overrides isolated from host bind mounts.
rm -rf "${RUN_DIR}"
mkdir -p "${RUN_DIR}/config" "${RUN_DIR}/module"

mkdir -p "${DIST_DIR}/systems" "${DIST_DIR}/logs" 2>/dev/null || true
ln -s "${DIST_DIR}/systems" "${RUN_DIR}/systems"
ln -s "${DIST_DIR}/logs" "${RUN_DIR}/logs"
# Server CLog writes to ./log (and ./Log); map all variants to the mounted logs volume
ln -s "${DIST_DIR}/logs" "${RUN_DIR}/log"
ln -s "${DIST_DIR}/logs" "${RUN_DIR}/Log"

rotate_log_if_needed "${DIST_DIR}/logs/${SERVER_BIN}.log"

# Support both ./config and ./Config lookups on case-sensitive Linux filesystems
ln -s "${RUN_DIR}/config" "${RUN_DIR}/Config"

# Stage config files: seed *.ini from *.ini.dist if missing, copy *.ini (LF-normalized)
# for safe patching, and symlink persistent *.dat state files directly to env/dist/config/.
CONFIG_SRC="${DIST_DIR}/config"
if [[ -z "$(ls -A "${CONFIG_SRC}" 2>/dev/null)" && -d "${DEFAULTS_DIR}/config" ]]; then
    CONFIG_SRC="${DEFAULTS_DIR}/config"
fi

if [[ -d "${CONFIG_SRC}" ]]; then
    for f in "${CONFIG_SRC}"/*.ini.dist; do
        [[ -e "${f}" ]] || continue
        base="$(basename "${f}" .dist)"
        copy_lf "${f}" "${RUN_DIR}/config/${base}.dist"
        if [[ ! -f "${CONFIG_SRC}/${base}" ]]; then
            if [[ -w "${CONFIG_SRC}" ]]; then
                cp "${f}" "${CONFIG_SRC}/${base}" 2>/dev/null || true
            fi
            copy_lf "${f}" "${RUN_DIR}/config/${base}"
        fi
    done
    for f in "${CONFIG_SRC}"/*; do
        [[ -e "${f}" ]] || continue
        base="$(basename "${f}")"
        case "${base}" in
            *.ini.dist)
                ;;
            *.ini|*.INI)
                copy_lf "${f}" "${RUN_DIR}/config/${base}"
                ;;
            *)
                ln -s "${f}" "${RUN_DIR}/config/${base}"
                ;;
        esac
    done
fi

# Stage module configs with .ini.dist fallback layering and CRLF normalization
MODULE_SRC="${DIST_DIR}/module"
if [[ -z "$(ls -A "${MODULE_SRC}" 2>/dev/null)" && -d "${DEFAULTS_DIR}/module" ]]; then
    MODULE_SRC="${DEFAULTS_DIR}/module"
fi

if [[ -d "${MODULE_SRC}" ]]; then
    for f in "${MODULE_SRC}"/*; do
        [[ -e "${f}" ]] || continue
        base="$(basename "${f}")"
        case "${base}" in
            *.ini|*.INI|*.ini.dist)
                copy_lf "${f}" "${RUN_DIR}/module/${base}"
                ;;
            *)
                ln -s "${f}" "${RUN_DIR}/module/${base}"
                ;;
        esac
    done
    for f in "${MODULE_SRC}"/*.ini.dist; do
        [[ -e "${f}" ]] || continue
        base="$(basename "${f}" .dist)"
        if [[ ! -e "${RUN_DIR}/module/${base}" ]]; then
            copy_lf "${f}" "${RUN_DIR}/module/${base}"
        fi
    done
fi

# Patch runtime copies of DN*.ini cleanly without touching mounted host files:
#   - [Resource] Path= -> GAMERES_PATH
#   - Docker inter-service hostnames & SQL user when IRINE_DOCKER_NETWORK=1
#   - PublicIp / PrivateIp / GameServer TcpPort & UDP StartPort
for ini in "${RUN_DIR}/config"/DN*.ini; do
    [[ -f "${ini}" ]] || continue
    ini_name="$(basename "${ini}")"
    awk \
        -v ini_name="${ini_name}" \
        -v res_path="${GAMERES_PATH}" \
        -v docker_net="${IRINE_DOCKER_NETWORK:-0}" \
        -v db_host="${IRINE_DB_HOST:-}" \
        -v db_user="${DN_APP_USER:-}" \
        -v log_host="${IRINE_LOG_HOST:-irine-logserver}" \
        -v dbsrv_host="${IRINE_DB_SERVER_HOST:-irine-dbserver}" \
        -v cash_host="${IRINE_CASH_HOST:-irine-cashserver}" \
        -v master_host="${IRINE_MASTER_HOST:-irine-masterserver}" \
        -v login_host="${IRINE_LOGIN_HOST:-irine-loginserver}" \
        -v public_ip="${IRINE_PUBLIC_IP:-}" \
        -v private_ip="${IRINE_PRIVATE_IP:-}" \
        -v tcp_port="${IRINE_GAME_TCP_PORT:-}" \
        -v udp_start="${IRINE_GAME_UDP_START_PORT:-}" \
    '
        BEGIN { sec = "" }
        {
            sub(/\r$/, "", $0)
            if ($0 ~ /^\[[^]]+\][[:space:]]*$/) {
                sec = $0
                sub(/^\[/, "", sec)
                sub(/\][[:space:]]*$/, "", sec)
                print $0
                next
            }
            if (sec == "Resource" && res_path != "" && $0 ~ /^[[:space:]]*Path[[:space:]]*=/) {
                print "Path=" res_path
                next
            }
            if (docker_net == "1") {
                if (db_host != "" && $0 ~ /^[[:space:]]*DBIP[0-9]*[[:space:]]*=[[:space:]]*(127\.0\.0\.1|localhost)[[:space:]]*$/) {
                    sub(/(127\.0\.0\.1|localhost)/, db_host, $0)
                }
                if (db_user != "" && $0 ~ /^[[:space:]]*(DBID[0-9]*|Log[0-9]*DBID)[[:space:]]*=/) {
                    key = $0
                    sub(/[[:space:]]*=.*$/, "", key)
                    print key "=" db_user
                    next
                }
                if (sec == "Connection") {
                    if ($0 ~ /^[[:space:]]*Log[[:space:]]*=[[:space:]]*(127\.0\.0\.1|localhost):/)       sub(/(127\.0\.0\.1|localhost)/, log_host, $0)
                    if ($0 ~ /^[[:space:]]*DB[0-9]+[[:space:]]*=[[:space:]]*(127\.0\.0\.1|localhost):/)   sub(/(127\.0\.0\.1|localhost)/, dbsrv_host, $0)
                    if ($0 ~ /^[[:space:]]*Cash[[:space:]]*=[[:space:]]*(127\.0\.0\.1|localhost):/)      sub(/(127\.0\.0\.1|localhost)/, cash_host, $0)
                    if ($0 ~ /^[[:space:]]*Master[0-9]*[[:space:]]*=[[:space:]]*(127\.0\.0\.1|localhost):/) sub(/(127\.0\.0\.1|localhost)/, master_host, $0)
                    if ($0 ~ /^[[:space:]]*Login[0-9]*[[:space:]]*=[[:space:]]*(127\.0\.0\.1|localhost):/)  sub(/(127\.0\.0\.1|localhost)/, login_host, $0)
                }
                if (ini_name == "DNGame.ini" && sec == "Info") {
                    if (udp_start != "" && $0 ~ /^[[:space:]]*StartPort[[:space:]]*=/) {
                        print "StartPort=" udp_start
                        next
                    }
                    if (tcp_port != "" && $0 ~ /^[[:space:]]*TcpPort[[:space:]]*=/) {
                        print "TcpPort=" tcp_port
                        next
                    }
                }
            }
            if (public_ip != "" && $0 ~ /^[[:space:]]*PublicIp[[:space:]]*=/) {
                print "PublicIp=" public_ip
                next
            }
            if (private_ip != "" && $0 ~ /^[[:space:]]*PrivateIp[[:space:]]*=/) {
                print "PrivateIp=" private_ip
                next
            }
            print $0
        }
    ' "${ini}" > "${ini}.tmp" && mv "${ini}.tmp" "${ini}"
done

# Warn clearly if a resource-dependent daemon starts with an empty/missing GameRes mount
case "${SERVER_BIN}" in
    DNDBServer64|DNCashServer64|DNMasterServer64|DNLoginServer64|DNVillageServer64|DNGameServer64)
        if [[ ! -d "${GAMERES_PATH}" ]] || [[ -z "$(ls -A "${GAMERES_PATH}" 2>/dev/null)" ]]; then
            echo "[IrineCore][WARN] GameRes directory '${GAMERES_PATH}' is missing or empty." >&2
            echo "[IrineCore][WARN] Set IRINE_GAMERES_PATH in .env or mount GameRes via docker-compose.override.yml." >&2
        else
            echo "[IrineCore] Using GameRes path: ${GAMERES_PATH}"
        fi
        ;;
esac

# Patch runtime odbc.ini safely with awk (handles special chars in passwords cleanly)
RUNTIME_ODBC="${RUN_DIR}/config/odbc.ini"
if [[ -f "${RUNTIME_ODBC}" ]]; then
    awk \
        -v db_host="${IRINE_DB_HOST:-}" \
        -v db_user="${DN_APP_USER:-}" \
        -v db_pass="${DN_APP_PASSWORD:-}" \
    '
        {
            sub(/\r$/, "", $0)
            if (db_host != "" && $0 ~ /^[[:space:]]*Server[[:space:]]*=/) { print "Server=" db_host; next }
            if (db_user != "" && $0 ~ /^[[:space:]]*Uid[[:space:]]*=/)    { print "Uid=" db_user; next }
            if (db_pass != "" && $0 ~ /^[[:space:]]*Pwd[[:space:]]*=/)    { print "Pwd=" db_pass; next }
            print $0
        }
    ' "${RUNTIME_ODBC}" > "${RUNTIME_ODBC}.tmp" && mv "${RUNTIME_ODBC}.tmp" "${RUNTIME_ODBC}"
    export ODBCINI="${RUNTIME_ODBC}"
fi

cd "${RUN_DIR}"
export LD_LIBRARY_PATH="${DIST_DIR}:${LD_LIBRARY_PATH:-}"

if [[ -x "${DIST_DIR}/${SERVER_BIN}" ]]; then
    echo "[IrineCore] Starting ${SERVER_BIN} (cwd=${RUN_DIR}, dist=${DIST_DIR})..."
    exec "${DIST_DIR}/${SERVER_BIN}"
else
    echo "[IrineCore] Executing custom command: $*"
    exec "$@"
fi
