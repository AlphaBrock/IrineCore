# =============================================================================
# IrineCore — apps/docker/download-gameres.ps1
# Automatically downloads and extracts the Cap 60 Dragon Nest GameRes archive
# on Windows hosts (idempotent — skips if Resource/ already exists).
#
# Usage:
#   .\apps\docker\download-gameres.ps1
#   .\apps\docker\download-gameres.ps1 -TargetDir .\env\GameRes -Force
# =============================================================================
param(
    [string]$TargetDir = "",
    [string]$Url = "https://github.com/IrineCore/IrineCore/releases/download/Cap60/Cap60GameRes.7z",
    [switch]$Force
)

$ErrorActionPreference = "Stop"

$RootDir = (Resolve-Path "$PSScriptRoot\..\..").Path
if ([string]::IsNullOrWhiteSpace($TargetDir)) {
    $TargetDir = Join-Path $RootDir "env\GameRes"
}

function Test-ValidGameRes([string]$Dir) {
    if (-not (Test-Path $Dir)) { return $false }
    $resDir = Get-ChildItem -Path $Dir -Directory -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -ieq "Resource" } | Select-Object -First 1
    if (-not $resDir) { return $false }
    $items = Get-ChildItem -Path $resDir.FullName -ErrorAction SilentlyContinue
    return ($items.Count -gt 0)
}

if (-not $Force -and (Test-ValidGameRes $TargetDir)) {
    Write-Host "[IrineCore][GameRes] Already populated at '$TargetDir' - skipping download." -ForegroundColor Green
    exit 0
}

# Locate 7-Zip executable (required to extract .7z archive natively on Windows)
$SevenZip = $null
foreach ($cand in @("7z.exe", "7za.exe", "C:\Program Files\7-Zip\7z.exe", "C:\Program Files (x86)\7-Zip\7z.exe")) {
    $cmd = Get-Command $cand -ErrorAction SilentlyContinue
    if ($cmd) { $SevenZip = $cmd.Source; break }
    if (Test-Path $cand) { $SevenZip = $cand; break }
}

if (-not $SevenZip) {
    Write-Host "[IrineCore][GameRes][WARN] 7-Zip (7z.exe) not found on Windows PATH." -ForegroundColor Yellow
    Write-Host "  When using Docker Compose ('docker compose up -d --build'), the 'irine-gameres-init'" -ForegroundColor Yellow
    Write-Host "  container automatically downloads and extracts Cap 60 GameRes inside Docker!" -ForegroundColor Yellow
    Write-Host "  For native Windows extraction, install 7-Zip (https://www.7-zip.org/) and re-run this script." -ForegroundColor Yellow
    exit 1
}

New-Item -ItemType Directory -Path $TargetDir -Force | Out-Null

$DownloadUrl = if (-not [string]::IsNullOrWhiteSpace($Url)) {
    $Url
} else {
    "https://github.com/IrineCore/IrineCore/releases/download/Cap60/Cap60GameRes.7z"
}

$TmpWork = Join-Path $TargetDir (".gameres-tmp-" + [System.Guid]::NewGuid().ToString("N").Substring(0, 8))
$ArchivePath = Join-Path $TmpWork "Cap60GameRes.7z"
$StageDir = Join-Path $TmpWork "extract"

New-Item -ItemType Directory -Path $StageDir -Force | Out-Null

try {
    Write-Host "[IrineCore][GameRes] Downloading Cap 60 GameRes archive (~703 MB)..." -ForegroundColor Cyan
    Write-Host "[IrineCore][GameRes] Source: $DownloadUrl"
    Write-Host "[IrineCore][GameRes] Target: $TargetDir"

    $curlExe = Get-Command "curl.exe" -ErrorAction SilentlyContinue
    if ($curlExe) {
        & $curlExe.Source -fL --retry 3 --retry-delay 5 --connect-timeout 30 -o $ArchivePath $DownloadUrl
        if ($LASTEXITCODE -ne 0) { throw "curl.exe download failed with exit code $LASTEXITCODE" }
    } else {
        $ProgressPreference = 'SilentlyContinue'
        Invoke-WebRequest -Uri $DownloadUrl -OutFile $ArchivePath -UseBasicParsing
    }

    $size = (Get-Item $ArchivePath).Length
    if ($size -lt 1048576) {
        throw "Downloaded file is unexpectedly small ($size bytes). The download URL may have returned an error page."
    }

    Write-Host "[IrineCore][GameRes] Extracting archive ($size bytes)..." -ForegroundColor Cyan
    & $SevenZip x -y "-o$StageDir" $ArchivePath | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "7-Zip extraction failed with exit code $LASTEXITCODE" }
    Remove-Item $ArchivePath -Force -ErrorAction SilentlyContinue

    # Normalize directory layout (handle GameRes/Resource vs direct Resource/)
    $foundRes = Get-ChildItem -Path $StageDir -Directory -Recurse -Depth 3 -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -ieq "Resource" } | Select-Object -First 1
    $srcRoot = if ($foundRes) { $foundRes.Parent.FullName } else { $StageDir }

    foreach ($item in (Get-ChildItem -Path $srcRoot -Force)) {
        $destPath = Join-Path $TargetDir $item.Name
        if (Test-Path $destPath) { Remove-Item $destPath -Recurse -Force }
        Move-Item -Path $item.FullName -Destination $destPath -Force
    }

    if (-not (Test-ValidGameRes $TargetDir)) {
        throw "Extraction completed, but Resource/ was not found in '$TargetDir'."
    }

    (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ") | Set-Content (Join-Path $TargetDir ".gameres_ready")
    Write-Host "[IrineCore][GameRes] Cap 60 GameRes is ready at '$TargetDir'." -ForegroundColor Green
}
finally {
    if (Test-Path $TmpWork) {
        Remove-Item $TmpWork -Recurse -Force -ErrorAction SilentlyContinue
    }
}
