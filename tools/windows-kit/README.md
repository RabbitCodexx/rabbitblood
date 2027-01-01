# Windows link files

Builds the `rabbit-toolchain` folder that lets `blood.exe` link Windows x64
programs with no Microsoft file: no Visual Studio, no Windows SDK and no
`vcruntime140.dll`. Everything in `lib/` is written or generated here.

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

Clang is needed to build this folder, not to use it.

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

## Check it

`check/start_test.c` and `check/start_dll.c` test the startup code from inside:
initializer order, arguments, environment, exit codes and functions, 32 threads
with thread-local storage, stack probes of many sizes, stack overflow, and
loading a DLL three times.

## Limits

- x64 only.
- Function names come from the Windows version that built the folder. A program
  that calls a function missing from an older Windows does not start there.
- C sources that include `windows.h` still need Microsoft's headers to compile.
- `/GS` stack cookies, C `__try` and C++ exceptions are not supported.
