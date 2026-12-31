# From process workers to native matrix multiplication

The experiments led to two decisions. Use independent native processes for
worker isolation. For dense matrix multiplication on macOS, pass NornPy's
existing float array buffers directly to Apple Accelerate. NornPy owns the
public numerical API and keeps a portable Norn implementation.

Unless noted otherwise, the measurements below are local observations on
the same Apple Silicon Mac, in temporary projects. They describe the
workloads tested and include the limits of the comparisons.

## 1. Process-worker experiments

Early native host experiments loaded separately compiled Norn code into a
persistent process. They switched implementations while calls were in
flight and verified that macOS unmapped the old image after the last call.
Later prototypes used explicit leases and runtime reference-count hooks to
hold an image while a closure remained reachable through a shared Norn
object graph. Heap strings owned by the runtime could outlive the image.
Static literals and opaque pointers needed explicit pins in those tests.

Four threads could execute native code concurrently in a shared session
when they shared only read-only state. Unsynchronized mutation of a
captured heap counter lost 31,246 of 80,000 increments even when the
closure lifetime was held fixed. The ordinary unsynchronized closure-call
test ended with a segmentation fault. A mutex-protected control completed
all 80,000 increments. Those results motivated process isolation for the
public [Norn Workers package](https://github.com/lesliesrussell/norn-workers).

The process-worker baseline ran three trials of 100,000 integer
request/reply pairs per worker count. The median was about 111,000 pairs
per second with one worker and 185,000 with eight. Idle worker RSS was
about 1.67 MiB per process, with another 1.7 MiB for the host. The first
single-worker launch took 67 ms. Subsequent single-worker launches
took 1.4–1.6 ms.

## 2. JSON Lines workload

The pipeline used [Norn Formats](https://github.com/lesliesrussell/norn-formats)
and Norn Workers. It read JSON Lines, decoded a typed job with an ID and an
amount, and returned ordered JSON Lines results. It kept at most four
records in flight. A deliberately failed worker produced an error record
and was restarted. Later records and the final partial batch completed.
Results arrived through an ordinary output pipe before the input reached EOF.

The first version sent the job through two integer requests and flushed
each result individually. A schema-specific compact encoding kept common
jobs in one request and used the original two-frame protocol for larger
integers. Flushing once per batch also reduced output work.

| Four-worker configuration | Median records/sec |
| --- | ---: |
| Two requests and a per-record flush | 23,128 |
| Compact requests | 30,859 |
| Batch flush | 34,078 |
| Compact requests and batch flush | 52,219 |

The optimized pipeline processed **1,000,000 records in 17.73 seconds**,
including worker startup, and every output matched an independent
calculation in order. Peak sampled host-plus-worker RSS was 8.89 MiB,
about the same as the 160,000-record run. Swap stayed at 131.06 MiB.
The compact encoding was specific to this schema. The general Workers
package still exposes integer messages.

## 3. CPU-heavy workload

A Mandelbrot fixture computed a 1536 × 1024 grid with a 500-iteration
limit, about 185 million total escape-loop iterations. One request
represented a row. All 1,024 row totals matched an independently compiled
C implementation in every run. Times are medians of three trials and
include launch, row messages, and shutdown.

| Workers | Seconds | Speedup |
| --- | ---: | ---: |
| 1 | 0.482 | 1.00× |
| 2 | 0.275 | 1.76× |
| 4 | 0.199 | 2.42× |
| 8 | 0.209 | 2.31× |

Eight workers and the host peaked at 15.2 MiB sampled RSS. Four workers
were fastest in this workload. The test sent small row indices and
returned row totals. It does not measure the cost of exchanging matrices
between processes.

## 4. NornPy baseline and BLAS probe

The first [NornPy preview](https://github.com/lesliesrussell/nornpy)
implemented dense vectors and row-major matrices with owned float arrays.
A fresh project installed the published tag, then compiled with networking
disabled. Both allocating and preallocated products matched Python for
56 rectangular and empty-shape cases.

At 256×256 with reused output, the initial scalar NornPy kernel took
11.14 ms per product. The equivalent plain C loop compiled at `-O3` took
2.58 ms. Disassembly showed scalar multiply and add instructions and
bounds branches in the Norn loop. The NumPy installation reported Apple
Accelerate as its BLAS backend.

A separate direct `cblas_dgemm` probe tested the same 56 shapes against
NumPy. The warmed 256×256 comparison measured 0.202 ms for direct
Accelerate and 0.221 ms for NumPy. Earlier runs measured lower NumPy
times with a different timing window. The warmed probe is evidence that
the same native backend gives both interfaces similar kernel performance.

A temporary LLVM adapter then passed Norn's array payloads directly to
Accelerate. It matched the 56 products, rejected invalid buffer contracts,
and wrote into the caller's destination. In the same process-inclusive
256×256 reuse test, the adapter took 0.135 ms, direct C Accelerate took
0.119 ms, and scalar NornPy took 11.47 ms. The LLVM adapter was a probe.
The supported implementation uses the compiler's ownership checker and a
runtime operation.

## 5. Supported implementation

The compiler checks two read-only binary64 array borrows and one exclusive
mutable borrow. The runtime checks buffer lengths and shape products,
resolves Accelerate lazily on macOS, and uses the existing array payloads.
The public NornPy API validates shapes before invoking the backend. NornPy
uses the scalar kernel when the backend is disabled or unavailable.

The compiler tests check an enabled product, a disabled backend that
leaves the destination intact, an empty inner dimension, and a malformed
buffer shape. They also reject non-float arrays, a missing mutable borrow,
and an output alias at compile time. The NornPy integration installs the
working package into a fresh project and checks 56 exact cases and 20
decimal cases with both backends and both allocation modes. Decimal
results use a relative and absolute tolerance of `1e-12`.

The final guard runs completed serially. Swap stayed at 131.06 MiB.

| Verification | Result | Peak job RSS |
| --- | --- | ---: |
| `just check` | Passed, including arm64 and x86_64 code generation | 383.2 MiB |
| `just check-debug` | Passed with AddressSanitizer and UndefinedBehaviorSanitizer | 2924.8 MiB |
| NornPy vendored tests with sanitized runtime | All 76 products passed with both backends and allocation modes | 184.3 MiB |

### Supported backend timings

The updated NornPy source was staged as a temporary Git package and
installed with `norn add` in a fresh consumer. The benchmark compiled
with networking disabled. All measured runs checked their result
against an independent calculation.

| Square size | Output mode | NornPy with Accelerate, ms | Direct C Accelerate, ms | NornPy fallback, ms |
| ---: | --- | ---: | ---: | ---: |
| 32 | Allocate | 0.00258 | 0.00191 | 0.02245 |
| 32 | Reuse | 0.00237 | 0.00162 | 0.02213 |
| 128 | Allocate | 0.02820 | 0.01961 | 1.45371 |
| 128 | Reuse | 0.02363 | 0.01947 | 1.48960 |
| 256 | Allocate | 0.16109 | 0.12340 | 11.57537 |
| 256 | Reuse | 0.13786 | 0.11760 | 11.58700 |

At 256×256 with reused output, the supported backend was about 84×
faster than the scalar fallback and took about 17% longer than direct C
Accelerate in the same process-inclusive test. The package benchmark
peaked at 82.2 MiB job RSS, including compilation.

### Reproduce the checks

From a compiler checkout, run the suites serially under the repository
guard.

```sh
just check
just check-debug
```

From a NornPy checkout with the matching compiler checkout already built:

```sh
python3 /path/to/norn/tools/run-guarded.py python3 tests/check.py \
  --norn /path/to/norn/tools/norn --nornc /path/to/norn/nornc
```

For a performance comparison, use square sizes 32, 128, and 256 with
4,096, 512, and 128 repeated products per process, respectively. Populate
the two flat arrays with `(i % 17 - 8) / 8` and
`((3*i) % 19 - 9) / 4`. Check the sum of the first and last result
elements across repetitions. Measure three process runs per size and
allocation mode, and divide the median wall time by the repetition count.
Run the same executable with `NORN_DISABLE_ACCELERATE=1` for the scalar
comparison. The direct C control uses the same inputs and calls
`cblas_dgemm` with `alpha = 1`, `beta = 0`, and row-major storage.

These timings include process startup and array initialization, amortized
across the products. The native comparison set `VECLIB_MAXIMUM_THREADS=1`.
A warm in-process NumPy timing is a separate
measurement. It can establish a performance range but cannot establish
a head-to-head winner against the process-inclusive numbers.

### Public worker API and NumPy

The [matrix-pool example](https://github.com/lesliesrussell/nornpy/tree/main/examples/matrix-pool)
uses the public Workers request API. Each of eight workers allocates two
inputs and an output once, then calls NornPy's `matmul-into` per request.
The example precomputes its checksum weights and reduces its exact binary
test data across independent accumulators.

A clean example project installed both staged packages with `norn add` and
compiled offline. These are median seconds for 64 independent products
over three runs on macOS arm64, with Accelerate on both sides and the
same requested BLAS thread limit.

| Matrix size | NornPy batch | NumPy batch | NornPy startup | NumPy startup |
| --- | ---: | ---: | ---: | ---: |
| 1024² | 0.3701 | 0.3700 | 0.0310 | 0.1503 |
| 1536² | 1.1397 | 1.1250 | 0.0479 | 0.1621 |

Batch times include checksums and worker messaging. Every checksum
matched the NumPy reference. At 1536², readiness RSS was 592 MiB for
NornPy and 1,123 MiB for NumPy. Peak RSS for the guarded run was 1,406 MiB
and swap stayed flat. Experiments with 64-byte array alignment and the
ILP64 Accelerate entry point did not establish an advantage sufficient
to change the runtime for this workload.
