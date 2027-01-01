# CUDA C++ MNIST baseline

This directory is an external CUDA C++ baseline for the hand-written PTX
dense kernel in [`../direct.c`](../direct.c). It is not required to build
RabbitBlood, and it is not part of the RabbitBlood host or compiler.

The math, packed layout and launch shape match that PTX kernel, so the same
source can later be built with `nvcc` and with Rysana's
[`ftlc-cuda`](https://github.com/rysana-os/ftlc/blob/master/docs/cuda.md).

Blood is by [Anomaly](https://github.com/anomalyco/blood) and its contributors
(MIT). RabbitBlood is an independent fork.

## What it computes

Signed INT8 dense layers: 784 → 256 → 128 → 10, shifts 11 and 8. One thread
owns one output neuron of one image. Four signed bytes share a 32-bit word, so
one `dp4a` does four multiply-adds. Weight word `p` of neuron `j` is stored at
`w[p * neurons + j]`. Hidden layers apply ReLU, a right shift and saturation
at 127, then pack four bytes per word. The last layer writes INT32 scores.
Before launch, every bias is checked with the same INT32 accumulation bound as
`rb_nvidia_open` in [`../direct.c`](../direct.c).

A timed round is one batch of 1,000 images: host copy into page-locked memory,
upload, three kernel launches, download, sync, and the output copy. CPU
verification is outside that round. Round 0 is warm-up. Verification then
covers all 10,000 images and 100,000 scores.

[`mnist.cu`](mnist.cu) is the kernel and host driver. With no `MODEL_DIR` it
uses the same fixed-seed network as [`gen_model.c`](gen_model.c). With
`MODEL_DIR` it reads `weights.bin`, `pixels.bin`, `expect.bin` and
`labels.bin`, the same names as [`bench/gpu`](../../../../bench/gpu).
`--dump SCORES_OUT` writes those 100,000 little-endian INT32 scores. A missing
CUDA device is a failure.

## Model files

The four `MODEL_DIR` files are not in this repository. [`gen_model.c`](gen_model.c)
writes a reproducible set from a fixed seed:

```sh
gcc -O2 gen_model.c -o gen-model
mkdir -p /tmp/mnist-model
./gen-model /tmp/mnist-model
```

On Windows:

```bat
cl /O2 gen_model.c /Fe:gen-model.exe
mkdir mnist-model
gen-model.exe mnist-model
```

## Build with nvcc

`dp4a` needs compute capability 6.1 or later. From this directory on Linux:

```sh
nvcc -arch=sm_61 -ccbin g++ -O2 mnist.cu -o mnist-cuda
nvcc -arch=sm_89 -ccbin g++ -O2 mnist.cu -o mnist-cuda
```

On Windows, from a Visual Studio developer prompt:

```bat
nvcc -arch=sm_61 -O2 mnist.cu -o mnist-cuda.exe
nvcc -arch=sm_89 -O2 mnist.cu -o mnist-cuda.exe
```

`sm_89` is the comparison GPU (Ada). Use a host compiler that your CUDA
toolkit supports.

## ftlc-cuda

`ftlc-cuda` is the Linux comparison build: experimental, x86-64 Linux only,
nvcc-compatible options. Its default architecture is `sm_100`, so this
baseline passes `sm_89` explicitly. Rysana documents it as tested on `sm_90`,
`sm_100` and `sm_103`, with `-arch` values from `sm_70` to `sm_121`. This
tree does not install `ftlc-cuda`.

```sh
ftlc-cuda -arch=sm_89 mnist.cu -o mnist-cuda
```

## Run

A CUDA device is required:

```sh
./mnist-cuda
./mnist-cuda MODEL_DIR --dump scores.bin
```

On Windows use `mnist-cuda.exe`. The program prints measured round times only
when a GPU run actually happens.
