# Stage 3 benchmark audit

Run the current arm64 audit with `python3 benchmarks/audit/run.py`. The
Norn list sum consumes the input and releases it during traversal. Its
separate cleanup phase has no work. The C contiguous and per-node malloc
versions still time their own cleanup phases independently.

The x86-64 reproduction commands below describe the historical adapter at
checkpoint `8eb6b4f`. Run them from a checkout of that checkpoint.


The original benchmark inputs and kernels were kept fixed. The launch-inclusive
results in [RESULTS.md](../RESULTS.md) are historical. This audit times the
kernels in-process.

| Workload | Input per iteration | Verified result |
| --- | ---: | ---: |
| Recursive fib | 25 | 75,025 |
| Arithmetic recurrence | 100,000 | 625,017 |
| Linked list build and sum | 10,000 nodes | 50,005,000 |

Both sides were Apple Clang 21 x86-64 Mach-O executables running through
Rosetta on Apple Silicon. The C kernels use `-O3`. The Norn kernels are
assembled from Norn's emitted x86-64 assembly. Each executable was timed in
ten separate processes, alternating language order. Each process repeats the
same input and checks every result until it has timed at least one second.
For the list, **both** build and sum independently accumulate at least one
second per process. The tables report the median microseconds per workload,
normalized by the iteration count. The raw logs report minimum sample time,
iteration counts, peak RSS, and audit binary size. The programs were not
timed concurrently.

The [reference C source](../reference.c) contains all three original C
algorithms. The [timed C adapter](c-adapter.c) invokes those exact fib and
arithmetic functions, and splits the original list code into build, sum and
free without changing its allocation or traversal. The
Historical Norn adapter (`benchmarks/audit/norn-adapter.c`) invokes the original compiled functions through
their closure slots. The [driver source](driver.c) defines the timing
boundaries. The runner prints the full commands in the
[before](before.txt) and [after](after.txt) logs. To reproduce from the repo:

```sh
just build
python3 benchmarks/audit/run.py
```

The runner copies the definitions above the input/output driver into a build
file without rewriting them, then appends assembly entry points that expose
the existing global closure slots. The concrete build commands for fib are:

```sh
./nornc build/benchmark-audit/fib-kernels.norn > build/benchmark-audit/fib-norn.s
# The runner appends the closure-slot accessor here.
cc -arch x86_64 -c build/benchmark-audit/fib-norn.s -o build/benchmark-audit/fib-norn.o
cc -arch x86_64 -std=c17 -O3 -Wall -Wextra -Werror -I. -Ibuild -DAUDIT_fib \
  -c benchmarks/audit/norn-adapter.c -o build/benchmark-audit/fib-adapter.o
cc -arch x86_64 -std=c17 -O3 -Wall -Wextra -Werror -DAUDIT_fib \
  benchmarks/audit/driver.c build/benchmark-audit/fib-adapter.o \
  build/benchmark-audit/fib-norn.o -o build/benchmark-audit/fib-norn
cc -arch x86_64 -std=c17 -O3 -Wall -Wextra -Werror -DBENCH_fib -DAUDIT_fib -I. \
  benchmarks/audit/c-adapter.c benchmarks/audit/driver.c -o build/benchmark-audit/fib-c
cc -arch x86_64 -std=c17 -O3 -Wall -Wextra -Werror -DBENCH_fib -DAUDIT_fib -I. \
  -S benchmarks/audit/c-adapter.c -o build/benchmark-audit/fib-c-adapter.s
```

## Fib assembly and overflow

- [C worker before](fib-c-before.s)
- [Norn worker before](fib-norn-before.s)
- [C worker after](fib-c-after.s)
- [Norn worker after](fib-norn-after.s)

The audited times are farther apart than the launch-inclusive timings.
Both source kernels implement `fib(n-1) + fib(n-2)`. For C, Clang turns the
second branch into a loop and accumulates partial results in registers:

```asm
leaq -1(%r14), %rdi
callq _run
leaq -2(%r14), %rdi
addq %rax, %rbx
cmpq $3, %r14
movq %rdi, %r14
ja LBB1_2
```

Norn makes both recursive calls through its word ABI, moves arguments through
a stack vector, and branches on signed overflow:

```asm
callq L_norn_scalar0
...
callq L_norn_scalar0
...
addq %rax, %r10
jno L_norn_scalar_ok6
callq _nr_overflow
```

The C reference does not check signed overflow. Both inputs stay in range.
The Norn overflow path was also exercised by incrementing
`9223372036854775807`: it printed `norn: integer overflow` and exited nonzero.

## List allocation

C allocates one contiguous slab of 10,000 linked nodes, 160,000 bytes. Build
includes `malloc`; sum follows the pointers without allocating. C calls
`free` after each sum. The audit reports cleanup separately for both languages.

Before the change, Norn's build and sum used boxed recursive frames, boxed
arguments, dynamic dispatch, and checked primitive calls. An allocation probe
showed 5,280,416 arena bytes used after build and 11,840,640 after sum, including
160 bytes of setup. The whole arena is released after each measured iteration.

After the changes, the probe measured 192 arena bytes after setup, 480,224
after build, and 480,256 after sum. That is 480,032 additional bytes for
build and 32 for sum. The sum itself traverses the original nodes and keeps
its accumulator unboxed. The remaining 32 bytes are its boxed return through
the audit adapter. Build still allocates linked cells and writes each mixed
`sexp` element. Sum still loads a mixed element, checks it, unboxes it, and
executes checked arithmetic. C uses smaller nodes and a compiler-optimized
pointer loop with a register accumulator. These measured allocations and
the emitted instruction paths explain the overhead. They are not a
statistical CPU profile.

```sh
cc -arch x86_64 -std=c17 -O3 -I. -Ibuild benchmarks/audit/arena-probe.c \
  build/benchmark-audit/list-norn.o -o build/benchmark-audit/arena-probe
build/benchmark-audit/arena-probe
```

## Corrected results

All times are median microseconds per workload.

| Workload | Norn before | C before | Norn/C before | Norn after | C after | Norn/C after |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Fib | 633.79 | 166.78 | 3.80× | 650.52 | 177.96 | 3.66× |
| Arithmetic | 1,360.45 | 77.91 | 17.46× | 1,432.72 | 80.09 | 17.89× |
| List build | 1,082.64 | 2.68 | 404.24× | 58.26 | 3.29 | 17.71× |
| List sum | 1,680.48 | 11.20 | 150.01× | 47.47 | 12.73 | 3.73× |
| List cleanup | 8.47 | 0.042 | — | 0.317 | 0.065 | — |

| Executable | Norn peak before → after | C peak before → after | Norn bytes before → after | C bytes before → after |
| --- | ---: | ---: | ---: | ---: |
| Fib | 3.26 → 3.27 MiB | 3.14 → 3.14 MiB | 71,320 → 78,352 | 8,896 → 8,896 |
| Arithmetic | 3.23 → 3.23 MiB | 3.14 → 3.14 MiB | 71,320 → 78,352 | 8,880 → 8,880 |
| List | 66.00 → 7.33 MiB | 4.52 → 4.52 MiB | 71,448 → 78,464 | 9,248 → 9,248 |

Fib and arithmetic were already word-lowered before this change. The fib
worker assembly is identical in the two runs. Absolute fib and arithmetic
times worsened in the after measurement, and the arithmetic ratio also
worsened. The corrected numbers miss the earlier 1.5× target. The list
build is about 18.6× faster than its own baseline, and sum about 35.4×
faster. The audit executable sizes above include the drivers and adapters.

To measure the LLVM path on Apple Silicon, run
`python3 benchmarks/audit/run.py` from the repository root. This uses
the same timing driver, input sizes, result checks, and ten-sample protocol
as the assembly audit. It compiles both programs as native arm64 Mach-O at
`-O3`. The list timings report build, sum, and cleanup separately.

The audit also times a C list built with a separate `malloc` for each
node. It frees every node during cleanup. The contiguous C allocation
remains the original reference. Norn's list kernel now declares a
`(list-of fixnum)` and sums the native words directly. The previous
mixed-list measurements remain in the published LLVM audit.
