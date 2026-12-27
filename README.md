# Windows x64 SDK source companion

Local packaging project for the RabbitBlood compiler on windows/native-sdk.
Keep the Blood checkout separate. The compiler repository excludes Python tooling.

## Build

Open an x64 Visual Studio developer prompt with the C++ tools and a Windows SDK.
Run a separate PowerShell 7 process from this directory with a standard x64
CPython 3.12 installation on PATH, including headers and import libraries.

```powershell
pwsh -File .\Build.ps1 -Compiler C:\stage\compiler -LLVM C:\stage\llvm -Checkout C:\src\blood -Build C:\stage\sdk-build
```

The compiler directory must contain blood.exe and its matching std-store.
Use the tested Windows Clang 21 distribution with clang.exe, lld-link.exe,
libxml2.dll and libwinpthread-1.dll and a host configuration targeting
x86_64-pc-windows-msvc. The packaging step writes its own relative
configuration. Use a new short build path, outside any source tree.
Stage.ps1 detects the Visual Studio 2022 toolset, redist and Windows SDK
from standard installation locations. For another layout adjust detection.

The helper builds the native libraries and bridge, tests the staged SDK
and creates an unsigned local installer. SDK.md contains end-user instructions.
Do not publish binaries without a separate review of component redistribution
terms and notices. No SDK libraries or Python runtimes are committed here.

The build also runs generator_checks.py to compile and import a new native
module from Blood exports. The script uses the bundled compiler, Clang and
LLD with the active CPython import library. See SDK.md for widget and module
generation examples. Keep this packaging project on the independent
windows/native-kit branch. The companion compiler branch is windows/native-sdk.

Use the matching compiler with portable object tracing enabled by BLOOD_KEEP_STAGE.
During Build.ps1, seed.py creates independent minimal, standard I/O and worker pool probes
in fresh workspaces. It only packages release objects with matching portable
keys and identical bytes in both builds of each pair. A separate program must
then compile with backing hits and run successfully. Keep the installation
directory trusted, including the runtime objects and native toolchain. The
installer verifies the payload before extraction. The compiler trusts installed
objects and does not recheck the distribution manifest on every invocation.
