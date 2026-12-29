# blas

Pure-Blood Basic Linear Algebra Subprograms (BLAS) Level 1, 2, and 3 service contract (`blas.Blas`),
shared overflow-safe validation and scaling helpers, and a pure-Blood reference provider (`blas.Ref`)
under `namespace blas`.

- **Not cryptography:** `pkg/blas` is dense floating-point linear algebra, distinct from `pkg/bls`
  (BLS12-381 signatures).
- **Pure and portable:** `caps: []`, zero `std.Unsafe`, zero FFI, and zero dependencies beyond
  `std`.
- **Native acceleration:** For LP64 CBLAS bindings (Apple Accelerate on macOS, OpenBLAS on Linux),
  use the separate [`pkg/blas/cblas`](cblas/) package (`blas.cblas.Live`).

## Operations

All matrices use **row-major** storage (element `(i, j)` of a `rows x cols` matrix with leading
dimension `ld` lives at `i * ld + j`). All 12 operations operate on real `f32` or `f64` slices and
are fallible via `fails { blas.Error }`:

| Level | Operations | Formula |
| --- | --- | --- |
| Level 1 | `sdot`, `ddot` | `sum_{i=0}^{n-1} x[i * incx] * y[i * incy]` |
| Level 1 | `saxpy`, `daxpy` | `y := alpha * x + y` |
| Level 1 | `sscal`, `dscal` | `x := alpha * x` |
| Level 1 | `snrm2`, `dnrm2` | `sqrt(sum_{i=0}^{n-1} x[i * incx]^2)` (overflow/underflow-scaled) |
| Level 2 | `sgemv`, `dgemv` | `y := alpha * op(A) * x + beta * y` (`A` is `m x n`) |
| Level 3 | `sgemm`, `dgemm` | `C := alpha * op(A) * op(B) + beta * C` (`C` is `m x n`, inner dim `k`) |

## CPU kernels

The fused update helper processes contiguous f32 vectors eight values at
a time. With a non-transposed right-hand matrix, `Ref.sgemm` accumulates
independent columns in SIMD lanes. It shares a tile of B across four
output rows and uses a wider column loop for leftover rows. Each dot
product still adds in increasing order of the inner dimension. The scalar
path covers transposed B and rows narrower than eight floats. No packing
buffer is required.

For contiguous particle or activation updates, callers can combine an
AXPY and scale into one pass through the destination.

```blood
blas.saxpy_scale(n, dt, acceleration, damping, mut velocity)?
```

This helper operates on the first `n` elements of two f32 slices. It
validates both lengths before writing and leaves any suffix unchanged.
It applies the same arithmetic as unit-stride `Ref.saxpy` followed by
`Ref.sscal`. A zero AXPY coefficient skips the input read. Scaling by
one leaves the result of the update unchanged. The helper is independent
of the `Blas` service and adds no provider requirement.

## Contract

- **Validation (shared with `blas.cblas`):**
  - `Error.InvalidStride { inc }`: any stride `incx` or `incy` is `0` (including when `n == 0`).
  - `Error.InvalidLeadingDim { expected, actual }`: a matrix leading dimension is less than
    `max(1, cols)` where `cols` is the stored column count of that matrix (`n` for `gemv`'s `A`,
    `k`/`m` for `gemm`'s `A`, `n`/`k` for `gemm`'s `B`, and `n` for `gemm`'s `C`), including when
    `rows == 0` or `cols == 0`.
  - `Error.DimensionOverflow`: computing the required element span overflows `u64` (and in
    `blas.cblas.Live`, any dimension, stride, or leading dimension exceeding `i32.MAX`).
  - `Error.BufferTooSmall { expected, actual }`: a slice has fewer elements than required:
    - Vector: `0` when `n == 0`, else `(n - 1) * inc + 1`.
    - Matrix: `0` when `rows == 0 || cols == 0`, else `(rows - 1) * ld + cols`.
  - When `n == 0`, `m == 0`, or `k == 0`, buffers requiring `0` elements are not read or written.
  - Validation fails before mutating output slices.
- **`alpha` and `beta` semantics:**
  - In `gemv` and `gemm`, `beta == 0.0` writes literal `0.0` rather than `0.0 * c[i]`, so `NaN` or
    `±Inf` in uninitialized output entries is overwritten with `0.0`. `beta == 1.0` leaves existing
    output entries unscaled before accumulating.
  - In `gemv` and `gemm`, `alpha == 0.0` (or zero inner/contraction dimension) does not read
    `A`, `B`, or `x`, so `NaN` values in those inputs cannot poison `y` or `C`.
  - In `saxpy` and `daxpy`, `alpha == 0.0` returns without reading `x` or writing `y`.
  - In `sscal` and `dscal`, `x[i * incx] = alpha * x[i * incx]` (with `alpha == 1.0` returning
    early).
- **Euclidean norm (`snrm2`, `dnrm2`):** `blas.Ref` uses scaled sum-of-squares accumulation
  (`f64` scaled accumulation for `snrm2`, and Blue's three-bucket exact power-of-two scaling with
  Neumaier-compensated sum-of-squares accumulation and a Newton-refined square root for `dnrm2`) so very
  large magnitudes (such as `1e30` in `f32` or `1e200` in `f64`) do not spuriously overflow, `f32`
  vectors do not stall in `f32` `ssq` accumulation (they accumulate in `f64`, though extreme lengths
  hitting `f64` `ssq` precision can still round, and `snrm2` does not guarantee 0-ULP rounding near
  `f32.MAX`), small squared terms are not silently dropped when added after a larger element, and
  tiny/subnormal magnitudes (such as `1e-30` in `f32` or `1e-200` in `f64`) do not underflow to
  zero. Because each `dnrm2` bucket accumulates already-rounded `y * y` (renormalized via
  FastTwoSum, keeping the guard window valid for `n <= 2^52`), ordinary normal inputs can still
  differ by 1 ULP from the correctly-rounded norm (and subnormals can double-round). When the big
  bucket lands within a few ULPs of the overflow boundary (`DNRM2_OVF_WIN_LO..=DNRM2_OVF_WIN_HI`),
  a cold, order-independent 192-bit fixed-point re-sum (`std.u64.mul_wide` and `std.u64.add_carry`,
  stepping down in 128-bit windows if truncated tail bits could carry) compares against the exact
  squared round-to-nearest-even midpoints `(2^1024 - k * 2^970)^2` for `k = 1, 3, 5` (which can
  produce a 1-ULP non-monotonic step across `DNRM2_OVF_WIN_LO`).
  Returns `+0.0` for `n == 0` or all-zero inputs, quiet `NaN` if any element is `NaN`, and `+Inf`
  if any element is infinite and none is `NaN`.
- **Precision:** `blas.Ref` is a straightforward reference implementation accumulating in each
  operation's element type (`f32` or `f64`), except `snrm2` (which accumulates its scaled sum of
  squares in `f64`) and `dnrm2` (which accumulates three power-of-two-scaled Neumaier-compensated
  buckets with a cold exact 192-bit fixed-point overflow-boundary re-sum and zero heap allocation). Optimized
  providers such as `blas.cblas.Live` may reassociate floating-point sums and use fused
  multiply-add, so results agree within standard floating-point rounding tolerances rather than
  bit-for-bit.

## Example

```blood
provide { blas.Ref } {
    let a: [f64; 4] = [1.0, 2.0, 3.0, 4.0]
    let b: [f64; 4] = [5.0, 6.0, 7.0, 8.0]
    let c: [f64; 4] = [0.0; 4]
    blas.Blas.dgemm(.NoTrans, .NoTrans, 2, 2, 2, 1.0, a, 2, b, 2, 0.0, mut c, 2)?
}
```

## Packed inference and parallel matrix products

`blas.q8_matvec(rows, cols, weights, x, scales, bias, mut out)` evaluates a
symmetric signed INT8 layer with zero point zero. Store each weight row
contiguously. Supply one combined input and weight scale and one bias per
row. The result is `f32(dot_i32(weights[row], x)) * scales[row] + bias[row]`.
The maximum supported width is 131071, which keeps every possible partial
sum representable as `i32`. A larger width fails with `DimensionOverflow`.
The function validates all slices before writing and requires no workspace.

`blas.sgemm_parallel(m, n, k, alpha, a, b, beta, mut c)` computes the
non-transposed product with packed row strides of k, n and n. Supply
`std.tasks.Tasks` at the call site. For example, a native application can
provide `std.tasks.PoolTasks`. The package itself acquires no scheduler
capability. One worker, fewer than eight rows, or at most 131072 scalar
products selects the serial path. Larger jobs divide the output into
disjoint groups of rows, preserving the serial accumulation order. At
64 or more rows per worker, SGEMM schedules up to eight groups per
worker so that idle workers can pick up remaining rows.
Use `Blas.sgemm` for arbitrary strides or transpose flags.

For a non-transposed right operand, the reference provider computes
independent columns in groups of eight floats or four doubles. Four rows
share each load from the right operand. On wide, aligned FP32 products,
the kernel traverses a narrow panel of the right operand across row
groups before advancing to the next panel. This improves locality without
packing the input or changing reduction order. For a partial group in a row of
at least eight floats, SGEMM reads the last eight valid columns and
writes only the unfinished columns. Narrower rows and DGEMM tails use
scalar arithmetic. Each output accumulates in increasing inner-index order, and
zero beta ignores the old output even when it contains NaNs. Both paths
use the original strides and require no packed copy or temporary matrix.
