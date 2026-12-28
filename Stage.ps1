param([Parameter(Mandatory)][string]$Compiler,[Parameter(Mandatory)][string]$LLVM,
      [Parameter(Mandatory)][string]$Destination)
$ErrorActionPreference='Stop'
$here=$PSScriptRoot
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) {throw 'Cannot stage SDK without MSVC x64'}
$version=(Get-Content -LiteralPath "$vs\VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt" -Raw).Trim()
if ($version -notmatch '^\d+(\.\d+){2,3}$') {throw 'Invalid toolset version'}
$tools="$vs\VC\Tools\MSVC\$version"
$redist=Get-ChildItem "$vs\VC\Redist\MSVC" -Directory | Where-Object Name -Match '^\d+(\.\d+){2,3}$' | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
$kitroot=Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\Lib'
$sdk=Get-ChildItem $kitroot -Directory | Where-Object { $_.Name -match '^\d+(\.\d+){3}$' -and (Test-Path "$($_.FullName)\um\x64\kernel32.lib") -and (Test-Path "$($_.FullName)\ucrt\x64\ucrt.lib") } | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (!$sdk) { throw 'No complete Windows SDK was found' }
$bin="$Destination/bin"
$llvmBin="$bin/rabbit-toolchain"
$lib="$llvmBin/lib"
$null=New-Item -ItemType Directory -Force "$Destination/tools","$Destination/examples/widgets","$lib","$Destination/share/blood","$Destination/examples/gui","$Destination/examples/hello","$Destination/python","$Destination/src/python"
foreach($f in 'clang.exe','lld-link.exe','libwinpthread-1.dll','libxml2.dll'){Copy-Item -LiteralPath "$LLVM/$f" -Destination "$llvmBin/" -Force}
foreach($f in 'oldnames','legacy_stdio_definitions','legacy_stdio_wide_specifiers','vcruntime','msvcrt','libcmt','libvcruntime'){Copy-Item -LiteralPath "$tools/lib/x64/$f.lib" -Destination "$lib/" -Force}
foreach($f in 'ucrt','libucrt'){Copy-Item -LiteralPath "$($sdk.FullName)/ucrt/x64/$f.lib" -Destination "$lib/" -Force}
foreach($f in 'kernel32','user32','gdi32','shell32','uuid','advapi32','ole32','oleaut32','ws2_32','bcrypt','synchronization','ntdll','psapi','winmm','userenv','shlwapi','comdlg32','comctl32','version','crypt32','secur32','iphlpapi','dbghelp','normaliz','dwmapi','imm32','d3d12','dxgi','dwrite','dcomp','dxguid'){
    Copy-Item -LiteralPath "$($sdk.FullName)/um/x64/$f.lib" -Destination "$lib/" -Force
}
Copy-Item -LiteralPath "$here/portable.py" -Destination "$Destination/tools/" -Force
Copy-Item -LiteralPath "$here/sources/compute.blood" -Destination "$Destination/examples/" -Force
Copy-Item -LiteralPath "$here/rbpython.py" -Destination "$Destination/tools/" -Force
Copy-Item -LiteralPath "$here/sources/rbpython.obj" -Destination "$llvmBin/" -Force
Copy-Item -LiteralPath "$here/sources/rbpython.c" -Destination "$Destination/src/" -Force
foreach($f in 'main.blood','package.blood'){Copy-Item -LiteralPath "$here/sources/widgets/$f" -Destination "$Destination/examples/widgets/" -Force}
Copy-Item -LiteralPath "$here/sources/rbwin.lib" -Destination "$lib/" -Force
Copy-Item -LiteralPath "$here/sources/rbwin.c" -Destination "$Destination/src/" -Force
foreach($f in 'main.blood','package.blood'){Copy-Item -LiteralPath "$here/sources/gui/$f" -Destination "$Destination/examples/gui/" -Force}
foreach($f in 'main.blood','main_tests.blood','package.blood'){Copy-Item -LiteralPath "$here/sources/hello/$f" -Destination "$Destination/examples/hello/" -Force}
foreach($f in 'rabbitblood.pyd','rabbit.dll'){Copy-Item -LiteralPath "$here/sources/python/$f" -Destination "$Destination/python/" -Force}
foreach($f in 'package.blood','rabbit.blood','bridge.c','rabbit.h'){Copy-Item -LiteralPath "$here/sources/python/$f" -Destination "$Destination/src/python/" -Force}
foreach($d in $bin,"$Destination/python","$Destination/examples/widgets","$Destination/examples/gui","$Destination/examples/hello"){
    Copy-Item -LiteralPath "$($redist.FullName)/x64/Microsoft.VC143.CRT/vcruntime140.dll" -Destination "$d/" -Force
}
[IO.File]::WriteAllLines("$llvmBin/clang.cfg",@('--target=x86_64-pc-windows-msvc','-L"<CFGDIR>/lib"'))
foreach($name in 'blood.exe','rabbitblood.exe'){Copy-Item -LiteralPath "$Compiler/blood.exe" -Destination "$bin/$name" -Force}
Copy-Item -LiteralPath "$Compiler/std-store" -Destination "$Destination/share/blood/" -Recurse -Force
Write-Output "Staged MSVC $version and SDK $($sdk.Name)"
