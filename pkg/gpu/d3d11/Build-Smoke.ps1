# Run from the Blood workspace root in a Windows x64 native tools shell.
# Only build the fixed example and its trusted package-owned C source.
[CmdletBinding()]
param(
    [string]$Blood = "blood.exe",
    [string]$Clang = "clang.exe",
    [Parameter(Mandatory)][string]$OutputDirectory
)
$ErrorActionPreference = "Stop"
if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT -or
    [Runtime.InteropServices.RuntimeInformation]::ProcessArchitecture -ne 'X64') {
    throw 'Use an x64 native tools shell on Windows.'
}
$dir = (New-Item -ItemType Directory -Path $OutputDirectory).FullName
$ir = Join-Path $dir 'ir'
$exe = Join-Path $dir 'RabbitBlood-GPU.exe'
& $Blood build gpu.d3d11.smoke.main --emit ir -o $ir
if ($LASTEXITCODE) { throw "Blood build failed ($LASTEXITCODE)" }

$shards = @(Get-ChildItem -LiteralPath $ir -File -Filter '*.ll' | Sort-Object Name |
    ForEach-Object { $_.FullName })
if (!$shards.Count) { throw 'No LLVM modules were emitted.' }
& $Clang -O3 -fms-runtime-lib=static -fuse-ld=lld '-Wl,/STACK:8388608' '-Wl,/Brepro' '-Wl,/OPT:REF' `
    @shards (Join-Path $PSScriptRoot 'compute.c') -ld3d11 -ld3dcompiler -lkernel32 -lsynchronization -lbcrypt -lws2_32 -llegacy_stdio_definitions -o $exe
if ($LASTEXITCODE) { throw "Windows link failed ($LASTEXITCODE)" }
Write-Output $exe
