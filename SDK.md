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

## Offline help

From the installed folder in PowerShell, list the topics or look up a code
from the first line of a compiler error. No project or internet access is required.

```powershell
.\bin\rabbitblood.exe guide list
.\bin\rabbitblood.exe guide ownership
.\bin\rabbitblood.exe guide errors
.\bin\rabbitblood.exe guide type_mismatch
.\bin\rabbitblood.exe --json guide service_wiring
```

The list covers checker diagnostics. For parser examples and runtime
failures see `guide language` and `guide traps`. For the Windows toolchain
layout and supported installer commands use this README.

## Editor support

Point your editor's language server client at `bin\rabbitblood.exe` with
the argument `lsp`, using standard input and output. Open the project
folder containing `package.blood`. Keep the executable and its SDK folders
together. The server uses the client's negotiated position encoding.

Type a prefix such as `ret` or the first letters of a public function
from another file in the same package and namespace. The server also
offers keywords and declarations from the current buffer.

Open a project with valid declarations first. In a function with a
parameter `r: Reading<Station>` and the declarations below, type
`r.station.` to request the fields of `Station`. Hover over `latitude`
for its type or use Go to Definition to jump to its name, even when
the declaration is in a different file with unsaved changes.

```blood
pub struct Station { pub label: str, pub latitude: u64 }
pub struct Reading<T> { pub station: T }
```

Completion uses the compiler's expression resolver for calls, indexing,
generic substitutions and field chains. It suggests receiver methods
from public companions, explicit trait bounds and concrete workspace
implementations. For example, given `pub trait Tag { fn tag(s: Self) -> u64 }`,
typing `s.ta` inside `fn read<T: Tag>(s: T)` offers `tag`. Ambiguous
trait names and specialized implementations can produce no suggestions.
Completion requires lexable input up to 256 KiB and returns up to 64
items. A dangling dot can trigger a separate in-memory analysis.
Hover follows declared types, local aliases and checked initializer
results. Checked reads are matched to their lexical binding, including
shadowed names, indexed elements and block results. For example, hover over `xs` in `xs[0].latitude` to see the
parameter type `Vec<Station>`. Hovering over a local initialized from
`xs[0]` can show its element type. Some lowered, generic or incomplete
expressions have no unique type at the selected position.

Use **Find All References** on an ordinary function, local binding,
nominal type or field access. The server searches the active workspace
and uses open drafts in preference to disk. It omits uncertain matches.
Explicit field labels in ordinary named struct constructors are indexed.
Generated code, dependencies, pattern shorthand and dynamic trait dispatch
can be missing. This is a snapshot of one project.

**Rename Symbol** supports ordinary workspace functions, constants,
structs, enums, traits, struct fields and local bindings.
For example, renaming `count` in `Item { count: 4 }` updates the matching
field declaration and accesses. In `Item { count }`, renaming the field to
`qty` produces `Item { qty: count }`. Renaming the local instead produces
`Item { count: qty }`. Select a declaration or explicit access to target
the field. Selecting the shorthand targets the local. Local renames can ignore unrelated functions that reuse the same
name. The server refuses conflicting names, unresolved uses, invalid
drafts and unsupported targets, including ambiguous same-name occurrences.
Choose a fresh ASCII identifier of up to 128 bytes.
Analysis checks the proposed edits together in memory before returning
a versioned workspace edit. Use an editor supporting `documentChanges`.
Review the preview before applying, particularly for closed files whose
versions are unknown. Repeat the request if a file changed externally.
The server never writes source files. Reference scans limit each
matching source file to 1 MiB.

## Working with borrowed strings

If a helper retains a string, pass `v.to_owned()` for a named
`v: view str`. Calling `v.clone()` keeps the same borrow. For a helper
that only reads the bytes, consider a `view str` parameter instead.
The checker also follows named views of generic fields. A helper that
retains a copy may require `T: std.Clone + std.Storable` when the
field's type could otherwise contain a borrow.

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

The SDK ships a small set of release runtime objects in share/blood/std-store/objs.
During packaging two independent builds must agree on each portable key and
all object bytes. Fresh projects can reuse matches without a local build cache.
Other configurations and missing objects fall back to the normal compiler.
Use `--self-profile build --release --opt 3` to see the backing object count.

## Repeat builds

For feedback without creating an executable, run `rabbitblood check` in
the same project. Keep the workspace, compiler and database consistent
between builds. Changing optimization level or target can require
different object files. The compiler still performs a final Windows link
when all objects are reusable. With the SDK's adjacent `clang.cfg` it
lets Clang apply the configuration directly and skips a redundant
linker discovery process.

## Native GUI

```powershell
Push-Location .\examples\gui
& $rb build --release -o Counter.exe
.\Counter.exe
Pop-Location
```

The counter uses a small Win32 static library compiled from src/rbwin.c.
Blood controls the event loop and count. The counter example uses one window, a label and a button. Set RB_GUI_SMOKE=1 for a hidden self-test.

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
No model files or network are required. Candidates have one mutable output
slice, same-index operations and no extra statements or calls. Besides float
arithmetic, u32 and u64 assignments can combine at least two bitwise operations
using &, | and ^. The word kernels use the chunk size of floats of equal width.
The optimizer recognizes unary kernels, multiple input slices and compound
assignments. It checks unguarded input lengths and executes the original loop
if a slice is too short. A serial fallback handles small
inputs and single-worker runs. Custom task providers may observe extra calls.
Unsupported syntax falls through unchanged. The compiler uses transformed
bytes for its cache key and leaves the source file alone. The regular build
command does not apply this experiment.

For a pure function with one mutable slice, RabbitDM can generate 128-bit
SIMD loads, arithmetic and stores without adding a task dependency. This
path supports f32, f64 and u32 expressions using parameter operands. It
leaves numeric literals and unknown operations alone. A scalar loop handles
the tail. Task-enabled float kernels can also parallelize simple operations
such as scaling. The SDK includes verified common worker pool objects for
new release projects. Use the ordinary serial build for comparison.

## Win32 widgets

From the SDK folder run the following in PowerShell.

```powershell
$rb = (Resolve-Path .\bin\rabbitblood.exe).Path
Push-Location .\examples\widgets
& $rb build --release -o Goals.exe
.\Goals.exe
Pop-Location
```

The tracker uses a Unicode label, button, checkbox, numeric edit, combo box,
progress bar, slider and list box. The Blood example declares the Win32 adapter
as an extern service. Control kinds 1–8 follow the order above. Use distinct IDs 200–65534
and call the API from the thread that opened the panel. The event loop returns
a control ID on activation, zero on close or a negative value on error.
The adapter supports one panel at a time. Call rb_grid with 1–8 columns, then
rb_cell with a zero-based column, span, top, height, vertical anchor (0–100)
and caption after the kind and ID. Cells divide the available width equally.
The anchor sets how much of the extra height moves the control down. The
minimum client area is 480 × 322 pixels. The grid holds up to 128 controls.
The caller chooses rows and avoids overlap.

Use rb_option to append items to a list or combo box. rb_value reads a
zero-based selection or the slider percentage (0–100). rb_set_value updates
them silently. User changes return the control ID through rb_next. rb_enable
turns a control on or off with 1 or 0. The tracker demonstrates these calls
by keeping a slider, progress bar and reset button in sync.

## Generate a native Python module

Use a trusted package that declares its exported symbols in the manifest.
With a full Windows x64 CPython 3.11+ installation including libs/python3.lib,
run the following from the SDK folder. Choose a new directory for each build.

```powershell
python .\tools\rbpython.py .\src\python rabbit --name physics --out .\pymod
python -c "import sys; sys.path.insert(0,'pymod'); import physics; print(physics.rb_lerp(2,4,0.25))"
```

The generator builds a Blood DLL and reads its generated C header. It emits
and compiles a CPython extension using the bundled native tools. Functions retain
their exported C names. Keep the .pyd and DLLs together. This is for the standard
GIL-enabled interpreter. Arguments are positional. Supported C ABI types are
signed and unsigned fixed-width integers, float, double and read-only byte
slices as arguments. Contiguous one-dimensional byte buffers such as bytes,
bytearray and memoryview are borrowed without copying. Keep the data stable
until the function returns. Results must be numeric scalars. The generated
.pyi file supplies positional signatures for editors. Unsupported signatures
stop generation before output publication. Calls hold the GIL. The adapter
does not sandbox native code.

## Build portable compute libraries

Use 64-bit Python 3.11+ on the Windows x64 build host. Run this from the SDK
root with a new output directory and trusted source.

~~~powershell
python -B tools\portable.py examples\compute.blood .\kernels rb_lerp rb_dist2 rb_limit --host
~~~

The command creates compute.h, a SHA-256 manifest, a Windows ARM64 DLL
and import library, and an Android ARM64 API 28 libcompute.so with 16 KiB
load alignment. The optional --host adds an x64 Windows DLL for testing.
Include the header and link the matching import library on Windows. For
Android, put libcompute.so under src/main/jniLibs/arm64-v8a and link it
from native code using the header. Java or Kotlin calls require a JNI adapter.

Use one LF-encoded Blood source file in namespace sample with a sample.main
entry, as in the example. Name the C exports rb_* and keep them reachable.
Only f64 results with one through eight f64 parameters are supported.
The linker takes user shards only. Code requiring the Blood runtime, standard
library objects, an allocator, external calls or OS services may fail to link.
The tool rejects unexpected exports, imports, target headers and signatures.
Use a short writable TEMP path for the compiler cache. If cleanup is blocked
the temporary cache can remain. This cross-builder does not create applications,
install anything on a device or run the compiler on ARM64.
