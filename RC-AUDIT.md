# Reference-counting audit

## Captured mutable bindings in the compiler

At checkpoint `8eb6b4f`, `./nornc bootstrap.norn` emitted one local LLVM
lambda. Its closure had one slot. The source is `out`, where the expansion
of `loop` captures `parts` and advances it with `setq`. The slot holds a
`sexp`, so the new cycle rule would reject this binding.

`out` now passes its cursor to a named tail call. The source traversal and
the emitted IR are unchanged. The compiler's other assignments update
globals, which its closures address as global slots instead of capturing
them as local references.

To inspect the compiler's local closures, run:

```sh
./nornc bootstrap.norn > /tmp/norn-compiler.ll
grep -E 'define internal tailcc i64 @norn_lambda_|@nr_word_closure\(.*@norn_lambda_' /tmp/norn-compiler.ll
```

## Repository-wide cycle audit

| Binding | Reason | Migration |
| --- | --- | --- |
| `parts` in the previous `out` implementation | The expansion of `loop` captured and reassigned a `sexp` cursor | The current `out` passes the cursor to a named tail call |
| `x` in `tests/common-lisp.norn` | An undeclared parameter defaults to `sexp`, and the counter closure both captures and writes it | Declare the counter state as an integer and explicitly convert at the mixed-data test boundary |
| `xs` in `tests/shared-lists.norn` | The reader captured a mixed list binding that the enclosing scope later reassigned | Capture the immutable alias `ys` and keep the independent reassignment of `xs` |

The audit covered the bootstrap compiler, macro definitions and their
uses, examples, benchmarks, test sources, and Norn inputs embedded in
shell tests. The core `let` macro captures its quoted body without writing
it. The generated `loop` and `dotimes` lambdas in the tail-call tests
capture `total`, whose initializer and updates are integers. The typed
counter and the existing rejected assignment fixture also capture
integer state. The schema registry used by the query macro is global.
Recursive loop and query helpers pass themselves as arguments and do not
capture their own closures.

## Compiler baseline

Before reference-counting changes, three native arm64 self-builds from
`bootstrap.norn` to a Mach-O object took 0.645, 0.641, and 0.636 seconds.
The median was **0.641 seconds**. Peak child RSS, measured with Darwin
`wait4`, was **702.14 MiB**. The timed commands read the same source and
used the system Clang at `-O3`.

The [native arm64 workload log](benchmarks/audit/rc-before.txt) records
ten runs with at least one second per timed phase, the exact build
commands, peak RSS, and binary sizes.

| Workload | Norn µs | C contiguous µs | C per-node malloc µs |
| --- | ---: | ---: | ---: |
| fib (25) | 294.753 | 175.475 | — |
| Arithmetic (100,000) | 104.049 | 101.044 | — |
| List build (10,000) | 19.656 | 2.096 | 44.421 |
| List sum (10,000) | 13.613 | 9.948 | 11.468 |
| List cleanup | 0.171 | 0.095 | 61.502 |

## Verification

`just check` passes the word ABI audit, the closure and macro tests,
both target rebuilds, and the tail-call suite. `just check-debug` rebuilds
from the C seed in a clean directory with live-object counts enabled and
AddressSanitizer and UndefinedBehaviorSanitizer on the C bootstrap and
runtime. The arm64 and x86-64 compilers reproduce their own objects and
finish the self-build with zero live counted objects.

The stress suite releases a 10-million-node typed list and a million
nested mixed cells. It also makes 100 million allocating tail calls with
a 256 KiB stack. The production runtime used 1.75 MiB peak RSS at 10
million allocating calls and 1.73 MiB at 100 million. The runtime caches
one released typed cell and one released mixed cell for reuse. Live
aliases prevent reuse until the final reference is released.

## Matched native arm64 measurements

The pre-RC baseline was rebuilt from `8eb6b4f`. Each workload and
implementation ran ten times, alternating order. Every timed workload
phase lasted at least one second per sample. Darwin `wait4` supplied
peak RSS. The C and Norn kernels and inputs are unchanged. The build
commands, sample times, peak RSS, and executable sizes are in the
[raw matched measurements](benchmarks/audit/rc-after.txt).

| Workload | Input | Arena Norn median | RC Norn median | C -O3 median | RC / C |
| --- | ---: | ---: | ---: | ---: | ---: |
| Recursive fib | 25 | 311.286 µs | 247.098 µs | 185.253 µs | 1.33× |
| Arithmetic loop | 100,000 | 107.161 µs | 107.278 µs | 106.780 µs | 1.00× |

Fib improved 20.6%. The arithmetic median increased 0.11%, with
overlapping sample ranges of 106.717–108.195 µs before and
106.777–107.985 µs after. The median paired change was 0.04%. The
arm64 hot instructions in both scalar kernels are identical before
and after, apart from relocation. Both retain their integer overflow
branches and have no reference-count operations in the kernels.

| List implementation | Build µs | Sum µs | Separate cleanup µs | Peak RSS MiB | Executable bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| Arena Norn | 19.686 | 13.607 | 0.169 | 2.09 | 121,032 |
| RC Norn | 86.849 | 201.506 | 0.019 | 2.83 | 110,408 |
| C contiguous | 2.153 | 9.646 | 0.091 | 1.97 | 34,280 |
| C per-node malloc | 46.702 | 11.896 | 64.674 | 1.81 | 34,288 |

Each list has 10,000 nodes and sums to 50,005,000. The C contiguous
version allocates one block. The C per-node version calls `malloc`
for each node. Both C versions free their storage in the separate
cleanup phase. The RC Norn summation consumes the input and releases
cells as it traverses them, so its sum time includes reclamation. Its
construction time also includes per-node allocation and live-allocation
bookkeeping. Those costs, larger cell metadata, and count updates in
the traversal make the total slower than both C versions and the old
bump allocator.

| Scalar executable | Arena Norn RSS MiB / bytes | RC Norn RSS MiB / bytes | C RSS MiB / bytes |
| --- | ---: | ---: | ---: |
| Fib | 1.69 / 120,968 | 1.64 / 110,376 | 1.59 / 33,880 |
| Arithmetic | 1.67 / 121,008 | 1.66 / 110,384 | 1.61 / 33,872 |

| Compiler self-build | Median wall time | Peak RSS | Compiler object bytes | Executable bytes |
| --- | ---: | ---: | ---: | ---: |
| Arena | 0.659 s | 702.14 MiB | 390,312 | 298,168 |
| RC | 1.585 s | 106.64 MiB | 745,680 | 487,464 |

All ten self-builds for each version emitted the matching compiler
object byte-for-byte. Reference counting reduced the compiler's peak
RSS by 84.8%. Self-build time increased, and the compiler object grew
with the static quote data and the additional cleanup instructions.

## Cell layout after the speed pass

The live runtime list cells are 8-byte aligned and use three machine
words on arm64 and x86-64. The production allocator requests 24 bytes
per cell. Darwin arm64 `malloc_good_size` reports 32 bytes after
rounding. Debug tracking adds a 24-byte allocation header before
rounding on arm64.

| Cell | Size | Byte offsets and fields |
| --- | ---: | --- |
| Typed runtime cell | 24 | 0 element word, 8 tail pointer, 16 packed count and element type |
| Mixed runtime cell | 24 | 0 tagged element word, 8 tail handle, 16 packed count and mixed-cell marker |
| Reader and syntax cell | 112 | 0 first `Value`, 32 rest `Value`, 64 count, 72 work-list link, 80 `sexp` view |

A tagged pointer supplies a runtime cell's `sexp` view. When its count
reaches zero, the count word holds the release queue link and destructor
kind. The 112-byte cells retain source locations during reading, macro
expansion, and compilation, and supply the layout for static quoted
lists. When a compact cell needs a source location, a syntax view keeps
the cell's identity and shares its contents.

The runtime keeps separate bounded free lists for the 24-byte and
112-byte sizes. Typed and mixed runtime cells share the 24-byte free
list. Each free list holds up to 256 cells. Debug builds free cells
immediately so sanitizer checks can detect stale accesses. No live
allocation registry is compiled into production.

The batch stress test builds and drops a 100-node list on every tail
call. Release-build peak RSS was 1.781 MiB at both 10,000 and one million
calls on a 256 KiB stack.

## Fib code placement

The earlier 20% difference reproduced by changing where the linked
function starts. For each checkpoint, a padding-only arm64 object was
linked between the unchanged runtime and the unchanged fib kernel
object. The padding used a global symbol in `.text` followed by
`.space N`, assembled with `cc -arch arm64 -c`. The same driver,
kernel and runtime objects were linked in that order apart from the pad.
Each placement ran five times for at least one second per sample.

| Checkpoint | Function offsets modulo 4096 | Build median range |
| --- | --- | ---: |
| Pre-RC | 4092, 0, 4, 16 | 246.47–310.00 µs |
| RC | 3944, 4088, 4092, 0, 4 | 263.22–339.08 µs |

At offset 4092, the pre-RC build took 310.00 µs and the RC build took
334.12 µs. Moving the same functions four bytes forward to offset zero
lowered those medians to 246.47 and 267.08 µs respectively. That
isolates placement as a cause of a difference of this size with the
same kernel instructions. The experiment identifies a 4 KiB address
boundary effect and leaves the processor-level mechanism undetermined.
The samples and actual addresses are in
[fib-layout.txt](benchmarks/audit/fib-layout.txt).

## List speed pass

Native arm64, ten alternating samples per variant. Every list build and
sum phase accumulated at least one second per sample. All kernels used
10,000 nodes and checked the result 50,005,000. The split driver keeps the
list live through summation and releases that owner in the free phase.
The consuming run transfers the owner to sum. Its reclamation is included
in the sum column.

| Version | Build µs | Sum µs | Free µs | Total µs | Peak MiB |
| --- | ---: | ---: | ---: | ---: | ---: |
| Arena `8eb6b4f` | 19.67 | 13.61 | 0.17 | 33.45 | 2.08 |
| First RC `ce870e4` | 81.91 | 130.05 | 97.03 | 309.47 | 2.83 |
| Compact RC `6067ea7`, before this pass | 77.51 | 129.08 | 82.05 | 288.60 | 2.08 |
| Compact RC with this pass, split | 59.54 | 22.30 | 82.24 | 164.11 | 2.08 |
| Compact RC with this pass, consuming | 59.26 | 89.97 | 0.03 | 149.44 | 2.08 |
| C `-O3`, one malloc per node | 43.48 | 11.31 | 60.14 | 114.91 | 1.81 |

Totals are medians of per-run totals. The split total is 1.43× the C
total, and the consuming total is 1.30×. The split sum phase alone is
1.97× C. The compiler inlines typed-list increments and shared
decrements, borrows an immutable local for scalar projection, and
defers a tail argument's `cdr` transfer until the remaining arguments
have been evaluated. A single-owner cell transfers its tail without
incrementing or decrementing the tail's count.

Process sampling was unavailable. Runtime event instrumentation
recorded 10,000 allocations and 9,744 frees before shutdown on a cold
list, with the last 256 cells in the free list. It recorded 10,000
single-owner transfers in consuming mode and 10,000 shared projections
in split mode. Build and free make up about 86% of split time. The
measured path supports borrowing local projections, with allocation
and reclamation accounting for most of the remaining difference.

| Compiler on identical input | Median object build | Median IR emission | Object bytes | Peak MiB |
| --- | ---: | ---: | ---: | ---: |
| Arena `8eb6b4f` | 0.664 s | 0.170 s | 389,488 | 701.66 |
| First RC `ce870e4` | 1.329 s | 0.723 s | 654,376 | 97.69 |
| After this pass | 1.367 s | 0.771 s | 654,376 | 97.70 |

The shared input is `bootstrap.norn` from `8eb6b4f` with only the
definition of `out` replaced by the tail-recursive version from
`ce870e4`. Its SHA-256 is
`ae90b14ddb2ad74362da4b2bac52c83c5c63ef8fe31c95ba35a6398ded011fa8`.
Using a version's own source would compare different work, and the
unmodified older source violates the newer capture rule.

The self-build is 2.06× the arena baseline and misses the 1.5× target.
Isolated IR emission adds 0.601 seconds, about 86% of the 0.703-second
end-to-end gap. The build emits a larger native object. Peak RSS is
86% lower. The list-specific changes do not address this front-end
cost. [Raw commands and samples](benchmarks/audit/rc-speed-pass.txt)
