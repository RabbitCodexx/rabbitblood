# Windows x64 native compiler

[RabbitBlood](../../README.md) builds on [Blood 0.0.29](https://github.com/anomalyco/blood/tree/v0.0.29). Anomaly and the Blood contributors created the language, verifier, assembler and original native compiler. RabbitBlood adds a Windows PE writer, build selection, calling convention adapters and direct NVIDIA support. RabbitBlood code uses the [MIT License](../../LICENSE). Preserve the [third-party notices](../../THIRD-PARTY-NOTICES.md) and [Unicode license](../../UNICODE-LICENSE.txt) too.

## Make a native-only kit

Start at the repository root on Windows x64. Use a working Blood 0.0.29 bootstrap compiler with its matching sealed standard library and release tools. These bootstrap steps still use LLVM. Run the examples in a fresh PowerShell session with no fixed `BLOOD_DB` shared between projects. Leave `BLOOD_CACHE_DIR` unset or choose a directory outside the source checkout. Stop on any nonzero build status.

```powershell
$root = (Get-Location).Path
$out = Join-Path $env:TEMP ("rabbitblood-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $out
blood build blood.drive.main --release -o "$out/blood.exe"
blood build gpu.ptx.kit.main --release -o "$out/emit.exe"
Set-Location "$root/tools/windows-kit"
blood build windows_kit.main --release -o "$out/kit.exe"
blood build windows_kit.check.main --release -o "$out/check-native.exe"
Set-Location $root
$env:BLOOD_STD_STORE = $null
& "$out/blood.exe" build --std-store "$out/std-store"
& "$out/kit.exe" --notices $root $out
$env:BLOOD_STD_STORE = "$out/std-store"
```

Only `blood.exe` and its matching `std-store` are needed for strict native builds. Keep the three notices alongside them. `emit.exe`, `kit.exe` and `check-native.exe` prepare or check the [direct CUDA example](native-cuda/README.md). The native-only folder has no `rabbit-toolchain`, clang, linker, Windows SDK or CUDA Toolkit. The [full release kit](README.md) is separate.

## Run a smoke test

```powershell
Set-Location "$root/tools/windows-kit"
& "$out/blood.exe" build windows_kit.values.main --native -o "$out/values.exe"
& "$out/values.exe"
$LASTEXITCODE
```

Expect `ok` and exit code 0. The [probe](values/main.blood) checks floating-point and spilled closure arguments, static and dynamic byte arrays, overlapping copies, Unicode strings, cloned vectors and a real Windows standard-output write.

`--native` selects the Windows x64 development backend and disallows fallback. An unsupported program fails the build. Check the exit code before running any previously built file. Leave `BLOOD_DEV_BACKEND` unset or choose `x64`. For a native attempt with fallback, set `BLOOD_DEV_BACKEND=x64` and use `--dev` with the full toolchain. Use `--release --opt 3` for the optimizing backend.

## Project map

| Component | Responsibility |
| --- | --- |
| [Build selection](../../compiler/drive/build/image.blood) | Check the host, target and build options before selecting a native image. |
| [Reachability](../../compiler/emit/dev/x64.blood) | Follow code and address references from the entry function. Reject unresolved imports or missing runtime definitions. |
| [ABI](../../compiler/asm/native/abi.blood) and [Windows adapters](../../compiler/asm/native/windows/abi.blood) | Lower verified functions, probe stack growth and translate supported integer and pointer calls to Win64. |
| [Closures](../../compiler/asm/native/windows/closure.blood) | Validate parameters and results. Pass stack captures in registers or through a separate frame for spilled arguments. |
| [Storage](../../compiler/asm/native/windows/buffer.blood) and [record fields](../../compiler/asm/native/windows/fields.blood) | Handle strings, supported buffers and flat owning fields. Use the process heap and copy initialized data only. |
| [Constant arrays](../../compiler/asm/native/place.blood) | Pool long byte literals only when the immediately preceding constant definitions prove every byte. Keep the result writable. |
| [Image writer](../../compiler/dev_x64/pe.blood) | Emit deterministic PE32+ console executables, import slots, thread storage when required, ASLR relocations and x64 unwind tables. Keep writable memory separate from executable code. |
| [Device linker](src/prelink.blood) and [runner](native-cuda/src) | Use the installed NVIDIA driver to prepare and execute signed INT8 networks without an SDK or a C bridge. |
| [Adaptive inference](cuda/src/stream.blood) | Serve CPU results during startup and validate scores and timing before switching to a GPU in release builds. |

## Build and release integration

The [build driver](../../compiler/drive/session/execute.blood) validates Windows output and header names before product reuse or compilation. Use ordinary filenames. A device name such as `NUL.exe` remains reserved with an extension. The [linker](../../compiler/drive_core/link_policy.blood) uses extended Windows paths for unambiguous long ThinLTO cache directories. If conversion would change the directory name it omits the optional cache.

When `--emit-header` publishes a library and C header together, the [publisher](../../compiler/drive_core/toolchain/link_publish.blood) checks both existing files for the Windows read-only attribute. If Windows denies creation of a hard link for the backup, it checks that the library is writable before renaming it aside. A late header failure triggers restoration of the previous library. With that fallback, readers can briefly see a missing file. Check the build exit code before loading the DLL.

To build a Windows DLL, see the [release kit](README.md#load-a-plugin). The [runtime interface](../../compiler/llvm/runtime/windows_plugin.blood) supplies host addresses to a hot-reload plugin. DLL builds still use LLVM. The strict executable path above has no DLL link step.

## Limits and verification

This backend supports closed programs with `fn main()` or `fn main() -> u8`. It does not yet replace the release optimizer, compiler bootstrap, entire standard runtime, general foreign ABI or all ownership and closure layouts. In particular, `std.sys.SystemStdio` pulls in scheduler and file helpers unavailable in a standalone image. The values probe uses explicit OS imports instead. Native traps use shorter diagnostics. Unsupported requests for debug symbols, sanitizer builds and optimized release output must fail in strict mode.

The target is Windows x64. No claims about ARM64 or other hosts follow from these tests. See the [measurement record](BENCHMARKS.md) for timings, limits and test commands.
