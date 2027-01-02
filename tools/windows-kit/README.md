# Windows link files

For standalone x64 programs, start with the [native compiler](NATIVE.md).
For a native executable that calls NVIDIA directly, see the [CUDA runner](native-cuda/README.md).
The instructions here cover the separate LLVM release kit.

The `rabbit-toolchain` folder lets `blood.exe` link Windows x64 programs
without Visual Studio, the Windows SDK or `vcruntime140.dll`. Everything
in `lib/` is written or generated here. The applications use Windows system
DLLs. The embedding runtime imports `_setjmp` from the installed `ntdll.dll`
and `longjmp` from `ucrtbase.dll` for recovery at exported calls.

| Part | Where it comes from |
|---|---|
| Startup code, thread-local storage, stack probe, `printf` family | `startup/` |
| Import libraries | Function names read from the DLLs that are part of Windows |
| Interface numbers for the UI and Direct3D 12 | `startup/shell_ids.c`, `startup/graphics_ids.c` |
| `lld-link.exe`, `LLVM-C.dll` | Copied from an LLVM release. Apache 2.0 with LLVM exceptions, so ship its licence too |

The libraries keep the names a link already asks for, such as `msvcrt.lib`.
Their contents are ours. Programs call `ucrtbase.dll` and `kernel32.dll`, which
are part of Windows 10 and later.

```powershell
blood build windows_kit.main --release -o windows-kit.exe
.\windows-kit.exe C:\path\to\llvm\bin startup out
```

Clang is needed to build this folder. The completed release kit runs without Clang.
Pass the `startup` directory in this checkout so the builder can read and
copy `LICENSE`, `THIRD-PARTY-NOTICES.md` and `UNICODE-LICENSE.txt` from the
repository root. The same three files can be copied into a native-only
folder with `windows-kit --notices REPO_ROOT OUT`.

RabbitBlood source changes use the [MIT License](../../LICENSE).
The optional LLVM binaries retain [LLVM's terms](https://llvm.org/docs/DeveloperPolicy.html#license).
The kit builder copies a `LICENSE.TXT` found one level above LLVM's `bin`
and warns if it is missing. Before redistributing any release kit, include
the license and third-party notices for the exact tools you ship.

## Build the CUDA-only compute kit

Use a fresh output directory. Start at the repository root with a matching
RabbitBlood 0.0.29 compiler. Keep the generated PTX files in a trusted build
directory. The packager embeds their bytes in the native archive.

```powershell
$out = Join-Path $env:TEMP "rabbit-kit-cuda"
New-Item -ItemType Directory -Path $out -ErrorAction Stop
blood build gpu.ptx.kit.main --release -o "$out/emit.exe"
& "$out/emit.exe" "$out/kernels"
Set-Location tools/windows-kit
blood build windows_kit.main --release -o "$out/kit.exe"
& "$out/kit.exe" C:\path\to\llvm\bin startup "$out" --cuda "$out/kernels"
```

Use LLVM 21 with C23 embed support. Copy the new `rabbit-toolchain` beside
the matching compiler and its std-store. This mode adds `rabbit_nvidia.lib`
and omits Direct3D and DXGI import libraries. Do not overlay a graphics kit.
See [gpu.cuda](cuda/README.md) for application builds and hardware checks.

Use `--cuda-local` in place of `--cuda` to link for the local NVIDIA card
at build time. Build the PTX with the emitter from this branch. The local
kit retains the portable path for different cards or driver rejection.
Keep generated device programs in a trusted build directory.

## Load a plugin

For a Windows x64 host and a plugin that share a Blood runtime, build both
with the same RabbitBlood compiler and the complete release kit. Replace
the entry names and destinations with those of your workspace.

```powershell
blood build host.main --release --export-rt -o host.exe
blood build plug.main --release --emit dylib -o plug.dll
```

The host loads the trusted plugin by absolute path. The plugin resolves one
versioned runtime table from the executable during DLL initialization.
Thread-local storage stays with the host. A missing table causes the load
to fail. The table name identifies the interface layout. It does not
authenticate code or guarantee compatibility across compiler versions.
Stop all calls and release plugin-owned objects, callbacks and worker
threads before unloading the DLL. Use `--emit cdylib` for a library with
its own runtime, including a library used from Python or C.

## Check it

`check/start_test.c` and `check/start_dll.c` test the startup code from inside:
initializer order, arguments, environment, exit codes and functions, 32 threads
with thread-local storage, stack probes of many sizes, stack overflow, and
loading a DLL three times. They also exercise the same jump-buffer layout
and frame argument as the Windows embedding runtime.

The compiler test in `compiler/drive/build/targets_tests.blood` builds
and loads a real plugin in both development and release mode. Running
this test requires Clang on the build machine for its small C host adapter.

## Limits

- x64 only.
- Function names come from the Windows version that built the folder. A program
  that calls a function missing from an older Windows does not start there.
- C sources that include `windows.h` still need Microsoft's headers to compile.
- `/GS` stack cookies, C `__try` and C++ exceptions are not supported.
