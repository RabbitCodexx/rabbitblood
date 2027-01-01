# CUDA C++ port of the MNIST INT8 kernel

This directory holds a CUDA C++ port of the hand-written PTX dense kernel in
[`../direct.c`](../direct.c). The math, packed layout and launch shape are the
same, so the same source can later be built with `nvcc` and with Rysana's
[`ftlc-cuda`](https://github.com/rysana-os/ftlc/blob/master/docs/cuda.md).

Blood is by [Anomaly](https://github.com/anomalyco/blood) and its contributors
(MIT). RabbitBlood is an independent fork.

## What it computes

Signed INT8 dense layers for MNIST: 784 → 256 → 128 → 10, batch of 1,000
images, shifts 11 and 8. One thread owns one output neuron of one image.
Four signed bytes share a 32-bit word, so one `dp4a` does four multiply-adds.
Weight word `p` of neuron `j` is stored at `w[p * neurons + j]`. Hidden layers
apply ReLU, a right shift and saturation at 127, then pack four bytes per word.
The last layer writes INT32 scores.

The host copies the batch up from page-locked memory, launches the kernel once
per layer, and copies 10,000 scores back. Block size is 32 channels by 16 rows,
the same as `execute()` in [`../direct.c`](../direct.c).

[`mnist.cu`](mnist.cu) is the kernel and a small host driver. With no argument
it builds a deterministic synthetic network. With `MODEL_DIR` it reads the same
`weights.bin`, `pixels.bin` and `expect.bin` files as [`bench/gpu`](../../../../bench/gpu).
It checks GPU scores against a packed CPU copy of the kernel and against an
unpacked scalar sum. It does not time anything.

## Build with nvcc

`dp4a` needs compute capability 6.1 or later. From this directory:

```sh
nvcc -arch=sm_61 -ccbin g++ -O2 mnist.cu -o mnist-cuda
nvcc -arch=sm_89 -ccbin g++ -O2 mnist.cu -o mnist-cuda
```

`sm_89` is the comparison GPU (Ada). Use a host `g++` that your CUDA toolkit
supports.

## ftlc-cuda

`ftlc-cuda` is the Linux comparison build: experimental, x86-64 Linux only,
nvcc-compatible options. Rysana documents it as tested on `sm_90`, `sm_100`
and `sm_103`, with `-arch` values from `sm_70` to `sm_121`. The comparison
card for this kernel is `sm_89`. This tree does not install `ftlc-cuda`.

```sh
ftlc-cuda -arch=sm_89 mnist.cu -o mnist-cuda
```

## Run

A CUDA device is required for the GPU path:

```sh
./mnist-cuda
./mnist-cuda MODEL_DIR
```

Without a device the program still checks the two CPU references and reports
that the GPU kernel was not run.
