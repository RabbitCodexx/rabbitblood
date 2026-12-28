param([Parameter(Mandatory)][string]$Compiler,[Parameter(Mandatory)][string]$LLVM,
      [Parameter(Mandatory)][string]$Bdev,
      [Parameter(Mandatory)][string]$Checkout,[Parameter(Mandatory)][string]$Build)
$ErrorActionPreference='Stop'
$Compiler=(Resolve-Path -LiteralPath $Compiler).Path
$LLVM=(Resolve-Path -LiteralPath $LLVM).Path
$Checkout=(Resolve-Path -LiteralPath $Checkout).Path
$Bdev=(Resolve-Path -LiteralPath $Bdev).Path
if (Test-Path -LiteralPath $Build) { throw 'Choose a new build folder outside both source trees' }
$Build=(New-Item -ItemType Directory -Path $Build).FullName
$python=(Get-Command python.exe).Source
$py=Split-Path $python
$null=Get-Command cl.exe,lib.exe
Copy-Item -LiteralPath "$PSScriptRoot/sources" -Destination "$Build/" -Recurse
foreach($f in 'pack.py','portable.py','rbpython.py','generator_checks.py','setup.cpp','Stage.ps1','smoke.py','python_checks.py'){Copy-Item -LiteralPath "$PSScriptRoot/$f" -Destination "$Build/"}
$env:BLOOD_DB="$Build/python-db"
$env:BLOOD_CACHE_DIR="$Build/python-cache"
$env:BLOOD_STD_STORE="$Compiler/std-store"
$env:BLOOD_CC="$LLVM/clang.exe"
$null=New-Item -ItemType Directory -Path "$Build/sources/python/.git",$env:BLOOD_CACHE_DIR
Set-Location "$Build/sources"
cl.exe /nologo /O2 /MD /c rbwin.c
if($LASTEXITCODE){throw 'Win32 build failed'}
lib.exe /nologo /OUT:rbwin.lib rbwin.obj
if($LASTEXITCODE){throw 'Win32 archive failed'}
cl.exe /nologo /O2 /MD /I"$py/include" /c rbpython.c
if($LASTEXITCODE){throw 'CPython adapter build failed'}
Set-Location "$Build/sources/python"
& "$Compiler/blood.exe" build rabbit --release --emit cdylib --emit-header rabbit.h -o rabbit.dll
if($LASTEXITCODE){throw 'Blood DLL build failed'}
cl.exe /nologo /O2 /LD /MD /I"$py/include" bridge.c rabbit.lib "$py/libs/python3.lib" /link /OUT:rabbitblood.pyd /LIBPATH:"$py/libs"
if($LASTEXITCODE){throw 'CPython bridge failed'}
Set-Location $Build
$kit="$Build/RabbitBlood SDK"
& "$Build/Stage.ps1" -Compiler $Compiler -LLVM $LLVM -Destination $kit
$guide="$kit/share/blood/guide"
& $Bdev gen-guide --root $Checkout --out $guide
if($LASTEXITCODE){throw 'Guide generation failed'}
& $Bdev gen-errors --root $Checkout --out "$guide/errors.md"
if($LASTEXITCODE){throw 'Diagnostic reference generation failed'}
$reference="$Checkout/skills/blood/references/errors.md"
if((Get-FileHash -LiteralPath "$guide/errors.md").Hash -ne (Get-FileHash -LiteralPath $reference).Hash){
    throw 'The generated diagnostics differ from the checkout. Verify the bdev version and refresh the reference.'
}
# Keep the manifest LF-only, including on Windows. The compiler rejects CR.
[IO.File]::AppendAllText("$guide/topics.tsv","`nerrors`t131072`tChecker diagnostics`tRun rabbitblood guide CODE for a single explanation and fix`n")
Copy-Item -LiteralPath "$Checkout/LICENSE","$Checkout/UNICODE-LICENSE.txt" -Destination "$kit/"
Copy-Item -LiteralPath "$PSScriptRoot/SDK.md" -Destination "$kit/README.md"
Copy-Item -LiteralPath "$Build/sources/mix.blood" -Destination "$kit/examples/"
& $python -B "$PSScriptRoot/seed.py" $kit
if($LASTEXITCODE){throw 'SDK runtime provisioning failed'}
& $python -B smoke.py $kit smoke
if($LASTEXITCODE){throw 'SDK verification failed'}
& $python -B "$PSScriptRoot/editor_checks.py" $kit
if($LASTEXITCODE){throw 'Language server checks failed'}
& $python -B -S python_checks.py $kit
if($LASTEXITCODE){throw 'CPython checks failed'}
& $python -B generator_checks.py $kit
if($LASTEXITCODE){throw 'Automatic module generation failed'}
& $python -B pack.py $kit "$Build/RabbitBlood-Setup-x64.exe"
if($LASTEXITCODE){throw 'Packaging failed'}
