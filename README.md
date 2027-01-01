# Windows x64 SDK source companion

Part of [RabbitBlood](https://github.com/RabbitCodexx/rabbitblood), an independent fork of [Blood](https://github.com/anomalyco/blood) by Anomaly and its contributors. MIT licensed, see [LICENSE](LICENSE).

Local packaging project for the RabbitBlood compiler on windows/native-sdk.
Keep the Blood checkout separate. The compiler repository excludes Python tooling.

## Build

Open an x64 Visual Studio developer prompt with the C++ tools and a Windows SDK.
Run a separate PowerShell 7 process from this directory with a standard x64
CPython 3.12 installation on PATH, including headers and import libraries.

```powershell
pwsh -File .\Build.ps1 -Compiler C:\stage\compiler -LLVM C:\stage\llvm -Checkout C:\src\blood -Bdev C:\stage\bdev.exe -Build C:\stage\sdk-build
```

The compiler directory must contain blood.exe and its matching std-store.
Supply a compatible Blood developer tool built from apps/bdev. Packaging uses
its gen-guide and gen-errors commands to stage offline documentation and
checks the generated diagnostic reference against the compiler checkout.
The installed SDK needs no bdev executable or network access to read it.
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

## Compare two Windows compilers

Use Python 3.11+ and trusted, local x64 binaries and sources. This runs the
programs it builds. Pin the application checkout to one upstream commit and
pair each compiler with its matching standard store. Use an empty destination
name that does not exist yet. From this repository run the following.

```powershell
python compare.py --upstream C:\up\blood.exe --std C:\up\std-store --sdk C:\RabbitBlood --checkout C:\blood --app bwc --out C:\results\words
python compare.py --upstream C:\up\blood.exe --std C:\up\std-store --sdk C:\RabbitBlood --checkout C:\blood --app bsort --out C:\results\sort
python compare.py --upstream C:\up\blood.exe --std C:\up\std-store --sdk C:\RabbitBlood --checkout C:\blood --app bhash --out C:\results\hash
python compare.py --upstream C:\up\blood.exe --std C:\up\std-store --sdk C:\RabbitBlood --checkout C:\blood --app btoml --out C:\results\toml
```

Each comparison defaults to six cold builds and 24 process runs per compiler.
Use even values for `--builds` and `--runs` to keep first position balanced.
The harness copies identical Blood sources, uses the SDK's Clang, sets
four jobs and eight threads, and gives each build fresh project and cache
directories. The OS page cache is left intact. Installed backing objects are
allowed and counted. Compare both the object counts and the timing spread.

The TOML test combines the upstream application and its parser package
in a two-member workspace. It queries the last of 4,096 station readings.
The other applications process 80,000 ASCII rows. Each build must run
successfully. Every run checks the requested reading, the complete sorted
records, the line, word and byte counts or the SHA-256 digest against Python and requires identical stdout between
variants. Execution times include process startup and captured output, with
the independent checks outside the timer. The final executable for each
variant is used for the runtime trials.

`inputs.json` records hashes and flags. `trials.jsonl` preserves each timing,
order, compiler label and output hash. Build folders contain raw profiles
that may include local paths. Use the medians and sample deviations to
describe these specific compiler distributions and applications. They
cannot establish a language-wide ranking or isolate a single optimization.

## Measure live editor changes

Run each trusted compiler against its matching sealed standard library.
Choose a fresh output directory for each session.

```powershell
python editor_bench.py C:\up\blood.exe C:\up\std-store C:\results\up-1
python editor_bench.py C:\RabbitBlood\bin\rabbitblood.exe C:\RabbitBlood\share\blood\std-store C:\results\rabbit-1
```

The server reads 160 types and their companion methods from a sibling
file. Each edit changes the public function name and a literal in a call
through a factory result. The client waits for the new document symbol
and rejects errors. Each edit is repeated with identical text and a higher
version to measure duplicate handling separately. After two warmup pairs,
the client records ten pairs of round-trip times in milliseconds in
`times.json`. Run several sessions in alternating order and compare each
category separately. Timings exclude startup and include client framing.
Pass `--local` on both sides to measure a call through an inferred local
such as `let s = makeRecord(); s.value()`.

## Audit warm builds

Use trusted Windows distributions and a fresh output directory.

~~~powershell
python warm_bench.py --upstream C:\up\blood.exe --std C:\up\std-store --previous C:\sdk15 --sdk C:\sdk16 --out C:\results\warm
~~~

The benchmark keeps an isolated database and project per compiler and
mode, rotating the order each trial. It times a fresh CLI process after
an edit and again without touching the source. Each edit changes the
expected program exit code. The harness runs every executable, checks
the code and requires identical release hashes on unchanged inputs.
Development builds can vary in debug metadata. The first pair primes
caches and is logged as trial zero, outside the reported medians.

Use `--profile` in a separate run for compiler stage times. All variants
use the current SDK's packaged Clang and their matching standard library.
The benchmark records executable and library hashes and individual
samples. It measures CLI latency independently of program startup.

## Cross-compile ARM64 objects

~~~powershell
python arm64_checks.py C:\sdk16 C:\results\arm64
~~~

The Windows x64 host generates LLVM IR for Windows ARM64 and Android
ARM64 API 28. The check verifies each target triple, calls packaged Clang
with an explicit target and default configs disabled, and validates each
COFF or ELF object header. This excludes the x64 SDK library paths.
The manifest records compiler, Clang and object hashes. The check stops
before linking. It does not install anything on a device, build an APK
or demonstrate native execution on either architecture.

## Link ARM64 libraries and check the example

Follow the portable compute instructions in [SDK.md](SDK.md) with --host.
From the kit source checkout, run the following against that output.

~~~powershell
python -B portable_checks.py C:\results\kernels --emulate --sdk C:\sdk17
~~~

The optional --sdk checks rejected builds and output isolation.
The optional --emulate switch needs the Unicorn Python module. It executes
the exported ARM64 instructions from both files with a simulated stack and
register arguments. The checks also call the x64 DLL natively, compare results
against Python, and reject mutated machine headers. Device loading and OS
integration require separate tests. Only use trusted build outputs.

Use editor_bench.py with --mixed to time edits combining a workspace
companion and Vec.len in the same expression.
