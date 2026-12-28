# Native benchmark results

Run `make bench STAGE="Stage N · description"` after the stage passes
`make check` and the compiler rebuilds byte-for-byte. Keep workload sizes fixed
across stages. The harness checks every result against an independent
calculation before including the measurement.

Times are median wall-clock milliseconds, including process launch. Peak
memory is the largest per-process resident set size from the timed trials.
Sizes are the bytes of the linked executable. The x86-64 builds on Apple
Silicon run under Rosetta, including the C reference. The short C workloads
are sensitive to process launch overhead.

The arithmetic workload uses the same recurrence in both languages. The earlier baselines use recursive batches. Starting with Lisp stage 2, the
Norn version uses a single tail-recursive loop with the same recurrence.
The list test builds and traverses linked nodes. The C version allocates its
nodes in one slab and frees it after summing. The array workload will run once
Norn supports contiguous arrays.

## Stage 1 · baseline

Darwin 27.2.0 on arm64. Executables target x86-64. C reference built with Apple clang version 21.0.0 (clang-2100.5.3.3) at `-O3`.
5 timed samples per executable after one warm-up. Norn compiler size 236,888 bytes.

| Workload (input) | Norn ms | C ms | Norn/C | Norn peak MiB | C peak MiB | Norn bytes | C bytes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| fib (25) | 42.711 | 7.303 | 5.85× | 97.31 | 3.13 | 35,240 | 8,496 |
| arithmetic (100,000) | 45.264 | 7.192 | 6.29× | 102.01 | 3.14 | 35,240 | 8,480 |
| list (10,000) | 11.775 | 6.749 | 1.74× | 15.27 | 3.30 | 35,240 | 8,664 |
| Array sum (pending arrays) | — | — | — | — | — | — | — |

## Stage 2 checkpoint · typed scalar functions

Darwin 27.2.0 on arm64. Executables target x86-64. C reference built with Apple clang version 21.0.0 (clang-2100.5.3.3) at `-O3`.
5 timed samples per executable after one warm-up. Norn compiler size 348,024 bytes.

| Workload (input) | Norn ms | C ms | Norn/C | Norn peak MiB | C peak MiB | Norn bytes | C bytes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| fib (25) | 8.498 | 7.481 | 1.14× | 3.19 | 3.16 | 35,752 | 8,496 |
| arithmetic (100,000) | 9.306 | 7.399 | 1.26× | 3.27 | 3.16 | 35,752 | 8,480 |
| list (10,000) | 14.802 | 7.251 | 2.04× | 17.89 | 3.36 | 35,752 | 8,664 |
| Array sum (pending arrays) | — | — | — | — | — | — | — |
## Lisp stage 1 · shared lists and macros

Darwin 27.2.0 on arm64. Executables target x86-64. C reference built with Apple clang version 21.0.0 (clang-2100.5.3.3) at `-O3`.
5 timed samples per executable after one warm-up. Norn compiler size 365,712 bytes.

| Workload (input) | Norn ms | C ms | Norn/C | Norn peak MiB | C peak MiB | Norn bytes | C bytes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| fib (25) | 6.930 | 6.071 | 1.14× | 3.20 | 3.14 | 65,728 | 8,496 |
| arithmetic (100,000) | 8.420 | 7.191 | 1.17× | 3.27 | 3.14 | 65,728 | 8,480 |
| list (10,000) | 13.780 | 7.013 | 1.97× | 16.96 | 3.30 | 65,728 | 8,664 |
| Array sum (pending arrays) | — | — | — | — | — | — | — |
## Lisp stage 2 · native tail calls

Darwin 27.2.0 on arm64. Executables target x86-64. C reference built with Apple clang version 21.0.0 (clang-2100.5.3.3) at `-O3`.
5 timed samples per executable after one warm-up. Norn compiler size 407,320 bytes.

| Workload (input) | Norn ms | C ms | Norn/C | Norn peak MiB | C peak MiB | Norn bytes | C bytes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| fib (25) | 6.420 | 5.748 | 1.12× | 3.20 | 3.14 | 70,472 | 8,496 |
| arithmetic (100,000) | 8.093 | 7.089 | 1.14× | 3.21 | 3.14 | 70,472 | 8,480 |
| list (10,000) | 14.792 | 9.651 | 1.53× | 15.28 | 3.35 | 70,472 | 8,664 |
| Array sum (pending arrays) | — | — | — | — | — | — | — |
## Lisp stage 3 checkpoint · typed functions and mixed data

Darwin 27.2.0 on arm64. Executables target x86-64. C reference built with Apple clang version 21.0.0 (clang-2100.5.3.3) at `-O3`.
5 timed samples per executable after one warm-up. Norn compiler size 440,312 bytes.

| Workload (input) | Norn ms | C ms | Norn/C | Norn peak MiB | C peak MiB | Norn bytes | C bytes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| fib (25) | 6.220 | 6.148 | 1.01× | 3.20 | 3.15 | 70,688 | 8,496 |
| arithmetic (100,000) | 7.667 | 6.481 | 1.18× | 3.21 | 3.14 | 70,688 | 8,480 |
| list (10,000) | 10.943 | 5.978 | 1.83× | 15.20 | 3.30 | 70,688 | 8,664 |
| Array sum (pending arrays) | — | — | — | — | — | — | — |

The [Stage 3 audit](audit/README.md) supersedes the launch-inclusive
comparisons above. It keeps the workload sizes fixed and measures ten
in-process runs with at least one second of timed work in each phase.
