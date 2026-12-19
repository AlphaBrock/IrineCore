#!/usr/bin/env bash
# =============================================================================
# IrineCore — apps/docker/deploy-all.sh
# Builds & starts the complete 9-container IrineCore stack (auto-populated
# MSSQL from data/sql/base + Nginx + all 7 server daemons).
# =============================================================================
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "${ROOT_DIR}"

if [[ ! -f ".env" && -f ".env.example" ]]; then
    cp ".env.example" ".env"
    echo "[IrineCore] Created .env from .env.example (review IRINE_GAMERES_PATH & IRINE_PUBLIC_IP)"
fi

for svc_dir in deploy/mssql deploy/webserver; do
    if [[ ! -f "${svc_dir}/.env" && -f "${svc_dir}/.env.example" ]]; then
        cp "${svc_dir}/.env.example" "${svc_dir}/.env"
        echo "[IrineCore] Created ${svc_dir}/.env from .env.example"
    fi
done

# Pre-create bind-mount directories with host user ownership before Docker mounts them
mkdir -p env/dist/config env/dist/module env/dist/systems env/dist/logs env/GameRes

if [[ -z "$(ls -A env/GameRes 2>/dev/null)" ]] && ! grep -qE '^IRINE_GAMERES_PATH=[^#]*[^./env/GameRes[:space:]]' .env 2>/dev/null; then
    echo "[IrineCore] env/GameRes is empty — irine-gameres-init will automatically download & extract Cap 60 GameRes during startup."
fi

echo "[IrineCore] Building and starting complete Docker cluster (DB + WebServer + GameRes init + 7 server daemons)..."
docker compose up -d --build "$@"
docker compose ps
