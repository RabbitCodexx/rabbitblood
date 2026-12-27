# RabbitBlood for Windows x64

Local experimental SDK. Use this build on this PC only. The installer contains
locally staged Microsoft and LLVM toolchain components. It is unsigned and has
not been cleared for redistribution. The SHA-256 payload check detects corruption
but does not authenticate the publisher.

Double-click Setup for a per-user installation under LocalAppData or use
`--dir "C:\Some Existing Parent\RabbitBlood"` for a new directory. Use
`--verify` to check the embedded payload. Existing installations are left alone.
There are no system PATH, service or registry changes. To uninstall, close the
tools and remove the installation folder after saving any work kept there.

## First program

In PowerShell from the installed folder, run

```powershell
$rb = (Resolve-Path .\bin\rabbitblood.exe).Path
& $rb --version
Push-Location .\examples\hello
& $rb check
& $rb test --engine native
& $rb build --release -o Hello.exe
.\Hello.exe
Pop-Location
```

To start a separate application, use `& $rb new MyApp --name myapp` in a
writable project directory. Keep the SDK intact. Its compiler looks for a
sibling rabbit-toolchain folder and a matching sealed standard library.
BLOOD_CC and BLOOD_STD_STORE take precedence if set. Unset inherited overrides
when testing the bundled tools. Leave BLOOD_DB unset for automatic workspace
separation. If deploying an executable to a machine without the x64 VC runtime,
the matching vcruntime140.dll must be available beside it or via an installed
runtime. This SDK targets Windows x64 and includes a subset of native import
libraries for Blood programs. Arbitrary C builds may need additional headers,
libraries and developer tools.

## Native GUI

```powershell
Push-Location .\examples\gui
& $rb build --release -o Counter.exe
.\Counter.exe
Pop-Location
```

The counter uses a small Win32 static library compiled from src/rbwin.c.
Blood controls the event loop and count. The adapter supports one window with
a label and button. Set RB_GUI_SMOKE=1 for a hidden self-test.

## CPython

With standard 64-bit CPython 3.11 or newer on Windows, run from the SDK folder

```powershell
python -c "import sys; sys.path.insert(0,'python'); import rabbitblood as rb; print(rb.lerp(2,4,0.25))"
```

python/rabbitblood.pyd uses the limited Python C API and calls rabbit.dll built
from src/python/rabbit.blood. Keep them together. The lines function counts LF
bytes in an immutable bytes object. A host Python runtime is required for this
optional extension. The compiler itself has no Python dependency.

## Experimental scheduling

```powershell
& $rb run --release --rabbitdm .\examples\mix.blood
```

Use this opt-in flag on already checked, standalone scripts with the standard
task pool. It applies a fixed scheduling policy calibrated offline by RabbitDM.
No model files or network are required. Safe candidates have a mutable output
slice, one length-guarded read-only slice, same-index operations, float
arithmetic and no extra statements or calls. A serial fallback handles small
inputs and single-worker runs. Custom task providers may observe extra calls.
Unsupported syntax falls through unchanged. The compiler uses transformed
bytes for its cache key and leaves the source file alone. The regular build
command does not apply this experiment.
