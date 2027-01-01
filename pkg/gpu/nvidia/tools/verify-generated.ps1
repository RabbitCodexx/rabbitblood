# Compare the hand-written NVIDIA kernel with generated PTX on one Windows PC.
# Run from the repository root in PowerShell 7. Results go to -OutDir, never into the repo.
# Keep -OutDir and the bootstrap workspace out of OneDrive.
[CmdletBinding()]
param(
    [string]$Blood = ".\blood.exe",
    [string]$ModelDir = "",
    [string]$OutDir = "$HOME\rb-nvidia-verify",
    [int]$Batches = 10
)
$ErrorActionPreference = "Stop"

function Assert-Exit([string]$what) {
    if ($LASTEXITCODE -ne 0) { throw "$what failed with exit $LASTEXITCODE" }
}

function Write-Result([string]$line) {
    Add-Content -LiteralPath $script:ResultFile -Value $line
    Write-Output $line
}

if ($PSVersionTable.PSVersion.Major -lt 7) { throw "PowerShell 7 is required." }
if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) { throw "This script runs on Windows." }
if ($OutDir -match '(?i)onedrive') { throw "Keep -OutDir out of OneDrive: $OutDir" }
if ($HOME -match '(?i)onedrive') { Write-Warning "HOME is under OneDrive; pass -OutDir to a local folder." }

$gitBash = Join-Path $env:ProgramFiles "Git\bin\bash.exe"
if (-not (Test-Path -LiteralPath $gitBash)) { throw "Git Bash was not found at $gitBash. Do not use WSL bash." }
if (-not (Test-Path -LiteralPath $Blood)) {
    throw "Compiler not found: $Blood. Stage with Git Bash (`$env:ProgramFiles\Git\bin\bash.exe tools/stage-bootstrap-ws.sh), then build blood.exe. Staging deletes its destination. See README.md."
}
if (-not (Get-Command clang.exe -ErrorAction SilentlyContinue) -and -not $env:BLOOD_CC) {
    throw "Clang was not found. Install LLVM or set BLOOD_CC to clang.exe."
}

$root = (Get-Location).Path
if (-not (Test-Path -LiteralPath (Join-Path $root "pkg\gpu\nvidia\direct.c"))) {
    throw "Run this script from the RabbitBlood repository root."
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$script:ResultFile = Join-Path $OutDir "verify-generated.txt"
Set-Content -LiteralPath $script:ResultFile -Value "verify-generated $(Get-Date -Format o)"
$head = git rev-parse HEAD
Assert-Exit "git rev-parse HEAD"
Write-Result "head=$head"
$bloodVersion = & $Blood --version
Assert-Exit "blood --version"
Write-Result "blood_version=$bloodVersion"
if (Get-Command nvidia-smi -ErrorAction SilentlyContinue) {
    $gpu = & nvidia-smi --query-gpu=name,driver_version --format=csv,noheader
    Assert-Exit "nvidia-smi"
    Write-Result "nvidia=$gpu"
} else {
    Write-Result "nvidia=nvidia-smi not found"
}
Write-Result "root=$root"
Write-Result "blood=$Blood"
Write-Result "out=$OutDir"
Write-Result "hand kernel: default direct.c kernel[]"
Write-Result "generated kernel: RB_NVIDIA_USE_GENERATED_PTX / dense_ptx.h"

$pkg = Join-Path $root "pkg\gpu\nvidia\package.blood"
$pkgText = Get-Content -LiteralPath $pkg -Raw
if ($pkgText -notmatch 'c_sources: \["direct.c"\]') { throw "unexpected gpu.nvidia package.blood Link line" }

function Build-One([string]$entry, [string]$outExe) {
    & $Blood build $entry --release -o $outExe
    Assert-Exit "build $entry -> $outExe"
}

$handSmoke = Join-Path $OutDir "nvidia-smoke-hand.exe"
$handBench = Join-Path $OutDir "gpu-bench-hand.exe"
Build-One "gpu.nvidia.smoke.main" $handSmoke
Write-Result "built hand smoke: $handSmoke (hand-written kernel[])"
if ($ModelDir -ne "") {
    Build-One "bench.gpu.main" $handBench
    Write-Result "built hand bench: $handBench (hand-written kernel[])"
}

$generatedLine = 'common: Link { c_sources: ["direct.c"], c_flags: ["-DRB_NVIDIA_USE_GENERATED_PTX"] }'
$plainLine = 'common: Link { c_sources: ["direct.c"] }'
try {
    $edited = $pkgText.Replace($plainLine, $generatedLine)
    if ($edited -eq $pkgText) { throw "could not enable RB_NVIDIA_USE_GENERATED_PTX in package.blood" }
    Set-Content -LiteralPath $pkg -Value $edited -NoNewline
    $genSmoke = Join-Path $OutDir "nvidia-smoke-generated.exe"
    $genBench = Join-Path $OutDir "gpu-bench-generated.exe"
    Build-One "gpu.nvidia.smoke.main" $genSmoke
    Write-Result "built generated smoke: $genSmoke (dense_ptx.h)"
    if ($ModelDir -ne "") {
        Build-One "bench.gpu.main" $genBench
        Write-Result "built generated bench: $genBench (dense_ptx.h)"
    }
} finally {
    git restore -- pkg/gpu/nvidia/package.blood
    if ($LASTEXITCODE -ne 0) { throw "git restore package.blood failed" }
}

Write-Result "running hand smoke"
& $handSmoke
Assert-Exit "hand smoke"
Write-Result "hand smoke exit 0"

Write-Result "running generated smoke"
& (Join-Path $OutDir "nvidia-smoke-generated.exe")
Assert-Exit "generated smoke"
Write-Result "generated smoke exit 0"

if ($ModelDir -ne "") {
    if (-not (Test-Path -LiteralPath $ModelDir)) { throw "MODEL_DIR not found: $ModelDir" }
    Write-Result "running hand bench nvidia"
    $out = & $handBench nvidia $ModelDir $Batches
    Assert-Exit "hand bench nvidia"
    $out | ForEach-Object { Write-Result $_ }
    Write-Result "hand bench nvidia exit 0"

    Write-Result "running generated bench nvidia"
    $out = & (Join-Path $OutDir "gpu-bench-generated.exe") nvidia $ModelDir $Batches
    Assert-Exit "generated bench nvidia"
    $out | ForEach-Object { Write-Result $_ }
    Write-Result "generated bench nvidia exit 0"

    Write-Result "running hand bench direct3d"
    $out = & $handBench direct3d $ModelDir $Batches
    Assert-Exit "hand bench direct3d"
    $out | ForEach-Object { Write-Result $_ }
    Write-Result "hand bench direct3d exit 0"
} else {
    Write-Result "MODEL_DIR omitted; skipped bench.gpu.main"
}

Write-Result "ok"
