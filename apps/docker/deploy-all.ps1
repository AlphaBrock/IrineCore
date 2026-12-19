# =============================================================================
# IrineCore — apps/docker/deploy-all.ps1
# Builds & starts the complete 9-container IrineCore stack (auto-populated
# MSSQL from data/sql/base + Nginx + all 7 server daemons).
# =============================================================================
param(
    [string]$RootDir = (Resolve-Path "$PSScriptRoot\..\..").Path,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$ExtraArgs
)

$ErrorActionPreference = "Stop"

Push-Location $RootDir
try {
    $rootEnv = Join-Path $RootDir ".env"
    $rootEnvExample = Join-Path $RootDir ".env.example"
    if (-not (Test-Path $rootEnv) -and (Test-Path $rootEnvExample)) {
        Copy-Item $rootEnvExample $rootEnv
        Write-Host "[IrineCore] Created .env from .env.example (review IRINE_GAMERES_PATH & IRINE_PUBLIC_IP)" -ForegroundColor Yellow
    }

    foreach ($svcDir in @("deploy\mssql", "deploy\webserver")) {
        $envPath = Join-Path $RootDir "$svcDir\.env"
        $examplePath = Join-Path $RootDir "$svcDir\.env.example"
        if (-not (Test-Path $envPath) -and (Test-Path $examplePath)) {
            Copy-Item $examplePath $envPath
            Write-Host "[IrineCore] Created $svcDir\.env from .env.example" -ForegroundColor Yellow
        }
    }

    # Pre-create bind-mount directories so Windows Docker Desktop mounts cleanly
    foreach ($relDir in @("env\dist\config", "env\dist\module", "env\dist\systems", "env\dist\logs", "env\GameRes")) {
        $fullDir = Join-Path $RootDir $relDir
        if (-not (Test-Path $fullDir)) {
            New-Item -ItemType Directory -Path $fullDir -Force | Out-Null
        }
    }

    $gameResDir = Join-Path $RootDir "env\GameRes"
    if ((Get-ChildItem -Path $gameResDir -Force -ErrorAction SilentlyContinue | Measure-Object).Count -eq 0) {
        Write-Host "[IrineCore] env\GameRes is empty - irine-gameres-init will automatically download & extract Cap 60 GameRes during startup." -ForegroundColor Cyan
    }

    Write-Host "[IrineCore] Building and starting complete Docker cluster (DB + WebServer + GameRes init + 7 server daemons)..." -ForegroundColor Cyan
    docker compose up -d --build @ExtraArgs
    if ($LASTEXITCODE -ne 0) { throw "docker compose up failed." }
    docker compose ps
}
finally {
    Pop-Location
}
