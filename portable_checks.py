"""Run the trusted compute example natively and under optional ARM64 CPU emulation."""
import argparse
import ctypes
import json
import math
from pathlib import Path
import random
import struct
import tempfile

from portable import build, digest, inspect_elf, inspect_pe, require


def bits(x):
    return struct.unpack("<Q", struct.pack("<d", x))[0]


def emulate(image):
    from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
    from unicorn.arm64_const import (UC_ARM64_REG_D0, UC_ARM64_REG_D1, UC_ARM64_REG_D2,
                                     UC_ARM64_REG_LR, UC_ARM64_REG_PC, UC_ARM64_REG_SP)

    exports, sections = image
    machine = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    base, end = 0x100000, 0x300000
    machine.mem_map(base, end-base)
    machine.mem_map(0x400000, 0x10000)
    for start, block, _ in sections:
        machine.mem_write(base + start, block)

    def call(name, values):
        for reg, x in zip((UC_ARM64_REG_D0, UC_ARM64_REG_D1, UC_ARM64_REG_D2), values):
            machine.reg_write(reg, bits(x))
        machine.reg_write(UC_ARM64_REG_LR, end)
        machine.reg_write(UC_ARM64_REG_SP, 0x410000)
        machine.emu_start(base + exports[name], end, count=512)
        require(machine.reg_read(UC_ARM64_REG_PC) == end, "Function failed to return")
        return machine.reg_read(UC_ARM64_REG_D0)
    return call


def rejected_builds(sdk):
    with tempfile.TemporaryDirectory() as temp:
        out = Path(temp) / "output"
        src = sdk / "examples/compute.blood"
        bad = Path(temp) / "integer.blood"
        bad.write_bytes(b'namespace sample\n@export("rb_bad")\npub fn bad(x: u64) -> u64 { x }\n'
                        b'pub fn main() -> u8 { if bad(1) == 1 { 0 } else { 1 } }\n')
        for source, names, message in [
                (src, ["rb_lerp;"], "Expected unique"),
                (src, ["rb_lerp", "rb_lerp"], "Expected unique"),
                (src, ["rb_nonexistent"], "Missing export"),
                (bad, ["rb_bad"], "Missing export"),
                (src, ["rb_lerp"], "new output")]:
            target = out.parent if message == "new output" else out
            try:
                build(sdk, source, target, names)
            except ValueError as exc:
                require(message in str(exc), f"Unexpected rejection for {names} {exc}")
            else:
                raise ValueError(f"Unexpected success for {names}")
            require(not out.exists() and bad.is_file(), "Rejected build changed the output")
    print("Passed five build rejection checks")


def check(directory, arm):
    manifest = json.loads((directory / "manifest.json").read_text())
    for path, expected in manifest["files"].items():
        require(digest(directory / path) == expected, "Output digest mismatch")
    win = (directory / "windows-arm64/compute.dll").read_bytes()
    android = (directory / "aarch64-linux-android28/libcompute.so").read_bytes()
    images = [inspect_pe(win), inspect_elf(android)]
    for fn, data, i in [(inspect_pe, win, struct.unpack_from("<I", win, 60)[0]+4), (inspect_elf, android, 18)]:
        damaged = bytearray(data)
        damaged[i] ^= 1
        try:
            fn(damaged)
        except ValueError:
            continue
        raise ValueError("Wrong machine type accepted")

    dll = ctypes.CDLL(str(directory.resolve() / "windows-x64/compute.dll"))
    runs = [emulate(image) for image in images] if arm else []
    rng = random.Random(1717)
    cases = [(0., -0., 1.), (-0., 0., -0.), (1., 1., 1.), (-42., -42., 5.),
             (5., -42., 5.), (1e-200, -1e-200, 1e-300), (1e150, 1e140, -1.),
             (math.inf, 0., 1.), (-math.inf, -1., 0.), (math.nan, 1., 2.)]
    cases += [tuple(rng.uniform(-1000, 1000) for _ in range(3)) for _ in range(1000)]
    for name, oracle in {
            "rb_lerp": lambda x, y, z: x + (y-x)*z,
            "rb_dist2": lambda x, y, z: x*x + y*y + z*z,
            "rb_limit": lambda x, y, z: y if x < y else z if x > z else x}.items():
        fn = getattr(dll, name)
        fn.argtypes = [ctypes.c_double]*3
        fn.restype = ctypes.c_double
        for args in cases:
            expected = oracle(*args)
            for result in [bits(fn(*args)), *(run(name, args) for run in runs)]:
                if math.isnan(expected):
                    require(math.isnan(struct.unpack("<d", struct.pack("<Q", result))[0]), name)
                else:
                    require(bits(expected) == result, f"{name} mismatch for {args}")
    print(f"Passed {3*len(cases)} cases per target, Windows x64 native and {len(runs)} emulated")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--emulate", action="store_true", help="use an existing Unicorn installation")
    parser.add_argument("--sdk", type=Path, help="also verify rejected builds with this SDK")
    args = parser.parse_args()
    if args.sdk:
        rejected_builds(args.sdk.resolve())
    check(args.directory, args.emulate)
