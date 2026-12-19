#!/usr/bin/env bash
# =============================================================================
# IrineCore — apps/docker/download-gameres.sh
# Automatically downloads and extracts the Cap 60 Dragon Nest GameRes archive
# into the target GameRes directory (idempotent — skips if already populated).
#
# Works both inside the Docker `irine-gameres-init` container and standalone
# on Linux/macOS/WSL hosts:
#   ./apps/docker/download-gameres.sh [TARGET_DIR]
#   ./irine.sh gameres download [TARGET_DIR]
#
# Environment variables:
#   IRINE_GAMERES_AUTO_DOWNLOAD  1 = download if missing (default), 0 = skip
#   IRINE_GAMERES_GDRIVE_ID      Google Drive file ID (default: Cap 60 GameRes.7z)
#   IRINE_GAMERES_URL            Optional direct HTTP(S) mirror URL override
#   IRINE_GAMERES_FORCE          1 = re-download even if GameRes exists
# =============================================================================
set -euo pipefail

TARGET_DIR="${1:-${IRINE_GAMERES_CONTAINER_PATH:-./env/GameRes}}"
AUTO_DOWNLOAD="${IRINE_GAMERES_AUTO_DOWNLOAD:-1}"
GDRIVE_ID="${IRINE_GAMERES_GDRIVE_ID:-10kBXFPaQiL9HS1wSancp1lQNLrUKycqA}"
CUSTOM_URL="${IRINE_GAMERES_URL:-}"
FORCE="${IRINE_GAMERES_FORCE:-0}"

# Check if TARGET_DIR already contains a valid GameRes layout (Resource/ + MapData/ or Resource/Ext)
has_valid_gameres() {
    local dir="$1"
    [[ -d "${dir}" ]] || return 1
    local has_res=0
    local has_map=0
    local d base lower
    for d in "${dir}"/*; do
        [[ -d "${d}" ]] || continue
        base="$(basename "${d}")"
        lower="$(printf '%s' "${base}" | tr '[:upper:]' '[:lower:]')"
        case "${lower}" in
            resource) has_res=1 ;;
            mapdata)  has_map=1 ;;
        esac
    done
    if (( has_res == 1 && has_map == 1 )); then
        return 0
    fi
    # Fallback: some Cap 60 server packs contain Resource/ with Ext/ & MapData/ inside Resource/
    if (( has_res == 1 )); then
        for d in "${dir}"/[Rr]esource/*; do
            [[ -e "${d}" ]] && return 0
        done
    fi
    return 1
}

# Normalize extracted layout so Resource/ (and MapData/ if present) live directly in TARGET_DIR
normalize_layout() {
    local stage_dir="$1"
    local dest_dir="$2"

    # Find the directory containing Resource/ (handles GameRes/Resource/ or direct Resource/)
    local res_parent=""
    local found_res
    found_res="$(find "${stage_dir}" -maxdepth 3 -type d -iname 'Resource' | head -n 1 || true)"
    if [[ -n "${found_res}" ]]; then
        res_parent="$(dirname "${found_res}")"
    else
        res_parent="${stage_dir}"
    fi

    mkdir -p "${dest_dir}"
    shopt -s dotglob nullglob
    for item in "${res_parent}"/*; do
        local name
        name="$(basename "${item}")"
        rm -rf "${dest_dir:?}/${name}"
        mv "${item}" "${dest_dir}/${name}"
    done
    shopt -u dotglob nullglob
}

if [[ "${FORCE}" != "1" ]] && has_valid_gameres "${TARGET_DIR}"; then
    echo "[IrineCore][GameRes] Already populated at '${TARGET_DIR}' — skipping download."
    exit 0
fi

if [[ "${AUTO_DOWNLOAD}" == "0" ]]; then
    echo "[IrineCore][GameRes] IRINE_GAMERES_AUTO_DOWNLOAD=0 and '${TARGET_DIR}' is not populated; skipping."
    exit 0
fi

for cmd in curl 7z; do
    if ! command -v "${cmd}" >/dev/null 2>&1; then
        echo "[IrineCore][GameRes][ERROR] Missing required tool '${cmd}'. Install curl and p7zip-full (7z)." >&2
        exit 1
    fi
done

mkdir -p "${TARGET_DIR}"

if [[ -n "${CUSTOM_URL}" ]]; then
    DOWNLOAD_URL="${CUSTOM_URL}"
else
    DOWNLOAD_URL="https://drive.usercontent.google.com/download?id=${GDRIVE_ID}&export=download&confirm=t"
fi

TMP_WORK="$(mktemp -d "${TARGET_DIR%/}/.gameres-tmp.XXXXXX" 2>/dev/null || mktemp -d /tmp/irine-gameres.XXXXXX)"
ARCHIVE_PATH="${TMP_WORK}/GameRes.7z"
STAGE_DIR="${TMP_WORK}/extract"

cleanup() {
    rm -rf "${TMP_WORK}"
}
trap cleanup EXIT

echo "[IrineCore][GameRes] Downloading Cap 60 GameRes archive..."
echo "[IrineCore][GameRes] Source: ${DOWNLOAD_URL}"
echo "[IrineCore][GameRes] Target: ${TARGET_DIR}"

curl -fL \
    --retry 3 \
    --retry-delay 5 \
    --connect-timeout 30 \
    --progress-bar \
    -o "${ARCHIVE_PATH}" \
    "${DOWNLOAD_URL}"

# Verify we received a real archive rather than an HTML error/quota page
ARCHIVE_SIZE="$(wc -c < "${ARCHIVE_PATH}" 2>/dev/null || echo 0)"
if (( ARCHIVE_SIZE < 1048576 )); then
    echo "[IrineCore][GameRes][ERROR] Downloaded file is unexpectedly small (${ARCHIVE_SIZE} bytes)." >&2
    echo "[IrineCore][GameRes][ERROR] Google Drive may have rate-limited the download or returned an HTML page." >&2
    head -c 300 "${ARCHIVE_PATH}" >&2 || true
    echo "" >&2
    exit 1
fi

MAGIC_HEX="$(od -An -tx1 -N6 "${ARCHIVE_PATH}" | tr -d ' \n')"
if [[ "${MAGIC_HEX}" != "377abcaf271c" ]]; then
    echo "[IrineCore][GameRes][WARN] File header (${MAGIC_HEX}) is not standard 7z magic; attempting 7z extraction anyway..." >&2
fi

echo "[IrineCore][GameRes] Extracting archive (${ARCHIVE_SIZE} bytes)..."
mkdir -p "${STAGE_DIR}"
7z x -y -o"${STAGE_DIR}" "${ARCHIVE_PATH}" >/dev/null
rm -f "${ARCHIVE_PATH}"

normalize_layout "${STAGE_DIR}" "${TARGET_DIR}"

if ! has_valid_gameres "${TARGET_DIR}"; then
    echo "[IrineCore][GameRes][ERROR] Extraction finished, but Resource/ was not found in '${TARGET_DIR}'." >&2
    ls -la "${TARGET_DIR}" >&2 || true
    exit 1
fi

date -u +"%Y-%m-%dT%H:%M:%SZ" > "${TARGET_DIR}/.gameres_ready"
echo "[IrineCore][GameRes] Cap 60 GameRes is ready at '${TARGET_DIR}'."
