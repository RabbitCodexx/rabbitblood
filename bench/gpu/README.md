# `bench/gpu`

Times one INT8 classifier (784 → 256 → 128 → 10, batches of 1,000 images) on
the CPU, Direct3D 11 and the direct NVIDIA path. Every score of every batch is
compared with a reference computed separately in 64 bits.

```powershell
blood build bench.gpu.main --release --opt 3 -o gpu-bench.exe
.\gpu-bench.exe nvidia MODEL_DIR 400
```

The first argument is `cpu`, `direct3d`, `nvidia` or `auto`. `MODEL_DIR` holds
`weights.bin`, `pixels.bin`, `expect.bin` and `labels.bin`, described in
[`main.blood`](main.blood). It prints one JSON line:

* `warm_ms`: mean of the last three eighths of the batches, transfers included
* `first_ms`: from preparing the plan to the first answer, file loading excluded
* `worst_ms`: the slowest single call
* `device_call`, `device_ms`: when a device took over
* `wrong`: scores that differ from the reference, out of `scores`

Exit 0 means no wrong score. Exit 5 means the required device is missing.
Compare paths in fresh processes, in rotating order, on an otherwise idle PC.
