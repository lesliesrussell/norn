# List-heavy compiler benchmark

`make bench-arena-rebuild` builds the archived `8eb6b4f` compiler and
rebuilds its source with the current compiler. It uses the byte-for-byte
input from the previous audit, with the already-recorded `out` fix from
`ce870e4`. The runner verifies the input SHA-256 and compares the complete
IR from both executables before taking ten alternating front-end and IR
samples. Neither measured process invokes Clang.

The final Make run measured 0.276 s for the rebuilt compiler and 0.190 s
for the arena compiler, or 1.45×. The IR matched at 1,707,301 bytes.
Median peak RSS was 12.05 MiB for the rebuilt compiler and 701.67 MiB
for the arena compiler. A separate ten-run comparison put the pre-pass
compiler at 0.764 s and the final compiler at 0.279 s on the same input.

Before this pass, there was no inferred borrowed calling convention for
ordinary parameters. The compiler did borrow a held immutable typed
list for a scalar `car` projection. Its ownership checker also marked a
short list of intrinsic operand checks as loans. That marking by itself
did not change the generated ABI. Array and file parameters already
have explicit borrow and move modes. Last-use transfer of owned roots
and single-owner typed-list `cdr` in tail arguments are also present.

## Profile

`make profile-arena-rebuild` instruments the rebuilt arena compiler's
LLVM call sites and attributes runtime work to the Norn function that
issued the call. It independently checks that the instrumented binary
emits identical IR. The [counts and top 20 functions for each event](list-heavy-profile.txt)
exclude nested repeats of the same event. Allocation counts cover managed
heap allocations and new atom entries. The sampling executable attributes
each CPU timer tick to a single category, preferring allocation or free
over an enclosing boxing or ownership operation. Both builds run with
the reference checks intact.

The sample estimates below scale the exclusive CPU proportions by the
prior matching 0.709 s run. They are estimates of time in the rebuilt
binary, not differences measured independently against the arena
binary. Arena execution also incurs some list access, allocation and
boxing costs, and the instrumentation changes code layout. The
maximum contribution to the 0.543 s gap from each category is therefore
approximate.

| Operation | Share of rebuilt CPU samples | Estimated time | Time as share of 0.543 s gap |
| --- | ---: | ---: | ---: |
| Retain | 9.5% | 67 ms | 12% |
| Release | 38.2% | 271 ms | 50% |
| Box | 9.7% | 69 ms | 13% |
| Allocate | 3.9% | 28 ms | 5% |
| Free | 0.1% | 1 ms | <1% |

Boxing produced existing nil values, inline fixnums, interned symbols,
and views of mixed lists. No allocations occurred inside the measured
boxing operations. A general boxing call can still allocate for a wide
integer without an existing box, a newly interned atom, or a
location-bearing mixed-list view.

## Matched optimizations

| Change | Rebuilt front end and IR | Arena on the same run | Ratio |
| --- | ---: | ---: | ---: |
| Baseline | 0.719 s | 0.169 s | 4.26× |
| Dispatch reference changes directly on the word tag | 0.537 s | 0.171 s | 3.13× |

Direct retain and release now check the immediate tag and dispatch
counted words without reading or reconstructing a `Value`. Integer
boxing and boolean constants also bypass generic boxing. The same
comparison input produced byte-identical IR.

| Change | Rebuilt front end and IR | Arena on the same run | Ratio |
| --- | ---: | ---: | ---: |
| Keep mixed-list views and compact heads as words | 0.399 s | 0.167 s | 2.39× |

Mixed-list count operations dispatch on the view pointer. Compact
`car` returns the existing head word, and `cdr` passes the
existing spine pointer. Releasing a shared word cell skips queue
drain when there is no work. The comparison emitted byte-identical IR.

The next lowering change borrows immutable local operands of list
projections, predicates and comparisons. A projection from a held
`sexp` list checks the list and uses a borrowed view. `car` still
retains a head returned as an owned result, and `cdr` retains a tail
that escapes the operation. Mixed runtime primitives can also read a
held `sexp` operand directly.

This brought rebuilt IR time to **0.324 s** versus **0.169 s**
for the arena binary, or **1.92×**, with byte-identical IR.

Direct calls now have an inferred borrowed variant. The analysis starts
with counted parameters and removes candidates whose value can escape,
be modified or be captured. It repeats until recursive and mutually
recursive calls agree. Function values still point to the owned entry.
A borrowed tail call only uses a loan already held outside the current
frame. Calls needing to transfer ownership use the owned entry.

In ten interleaved runs the borrowed variant measured **0.289 s** versus
**0.327 s** with intrinsic borrowing alone and **0.168 s** for the arena
compiler. That is a 12% improvement to **1.72×**, with byte-identical IR.

Inlining the common mixed-word count path saved another 6% in an
interleaved run (0.304 s to 0.286 s). The generated helpers skip
immediate integers and reuse the existing typed-cell count helpers
for tagged list words. Other words and last-owner list releases still
use the runtime path. An independent experiment specializing predicate
calls in C had a gain under 1%, within run-to-run variation, and was
dropped.

Widening an immutable, predicate-refined binding now retains its
existing tagged word in place of extracting and boxing it again.
This saved 7% (0.307 s to 0.287 s) in an interleaved run. A separate
experiment bypassing repeated narrowing checks for integers, strings
and lists measured 0.289 s against its 0.288 s control. It was dropped.

The debug runtime sends mixed-list count changes through the
sanitizer-instrumented C path. A dedicated use-after-free probe
confirmed that a generated retain on a freed mixed-list cell is
reported by AddressSanitizer. With that guard in place, a matched
interleaved run measured 0.324 s versus 0.228 s for the arena binary
(1.42×).

The final profile recorded 27.93 million retain operations, 40.88 million
releases and 17.54 million boxing operations. The baseline counts were
70.78 million, 91.16 million and 32.76 million respectively. Allocation
and free counts were unchanged. The final [counts and top 20 functions
for each event](list-heavy-profile-after.txt) also include the remaining
boxing kinds and their allocations. The final sampling run attributes
inlined count operations to generated code rather than to the runtime
count categories.

## Typed source tree

These ten alternating runs reused the locked compiler input from the
arena comparison. This measures the running compilers' front end and
IR emission. The object-generation invocation and Clang are outside
the timed interval.

| Compiler | Time | Median peak RSS | Executable bytes |
| --- | ---: | ---: | ---: |
| Compiler before typed source tree (prior isolation build) | 1.124 s | 12.02 MiB | 675,496 |
| Typed tree at `0c09044` | 1.236 s | 13.74 MiB | 744,472 |
| Typed tree with the list pass | 1.061 s | 14.87 MiB | 1,871,976 |

The typed-tree compiler runs 14% faster on this input. Its executable
is larger because the compiler emits specialized direct-call entries
and inlines reference-count paths.

With object generation included, five interleaved runs on that same
input measured 1.968 s before and 5.242 s after. The object grew from
654,376 to 1,399,464 bytes and reported peak RSS rose from 97.50 to
254.81 MiB. The larger inlined and specialized IR takes more work for
Clang to optimize. This cost is outside the front-end benchmark.

## Native arm64 kernels

The fixed kernels and inputs ran in ten interleaved rounds. Each sample
timed at least one second of repeated work. The table reports median
microseconds per invocation. The C binaries were compiled at `-O3`.

| Kernel (input) | Norn before | Norn after | Plain C | Checked C |
| --- | ---: | ---: | ---: | ---: |
| fib (25) | 335.70 | 335.55 | 268.43 | |
| Arithmetic (100,000) | 147.54 | 147.76 | 147.27 | |
| Array sum (100,000) | 44.67 | 44.71 | 21.58 | 42.12 |
| In-place sort (192) | 6.50 | 6.52 | 6.29 | 6.36 |
| Flat matrix multiplication (24) | 16.07 | 16.09 | 4.18 | 16.05 |

All six standalone Norn kernel objects were byte-identical before and
after. The arithmetic kernel and the three array kernels generated the
same code, including their overflow and bounds checks. Arithmetic and array medians differed by less than 0.3%.

| List phase (10,000 nodes) | Norn before | Norn after | C slab | C malloc per node |
| --- | ---: | ---: | ---: | ---: |
| Build | 88.55 | 83.36 | 3.07 | 64.33 |
| Sum | 130.37 | 124.22 | 12.44 | 15.93 |
| Free | 0.037 | 0.033 | 0.152 | 88.39 |

Norn's list sum consumes and releases the list spine during traversal,
so its cleanup phase has no remaining cells. C walks the list and
then frees either the slab or every individual node. This benchmark
uses typed fixnum lists, so timing changes here do not account for the
gains on the mixed-list compiler workload.

Median peak RSS and linked executable size for the same runs.

| Kernel | Norn before (MiB / bytes) | Norn after (MiB / bytes) | C (MiB / bytes) |
| --- | ---: | ---: | ---: |
| fib | 1.62 / 162,568 | 1.62 / 162,744 | 1.59 / 33,880 |
| Arithmetic | 1.63 / 162,576 | 1.61 / 162,752 | 1.61 / 33,872 |
| List | 2.06 / 162,568 | 2.08 / 162,744 | 1.95 / 34,280 · 1.80 / 34,288 (malloc) |
| Array sum | 3.31 / 162,552 | 3.31 / 162,744 | 3.17 / 33,880 · 3.19 / 33,880 (checked) |
| In-place sort | 1.75 / 162,552 | 1.75 / 162,744 | 1.62 / 33,880 · 1.62 / 33,888 (checked) |
| Matrix | 1.75 / 162,584 | 1.74 / 162,776 | 1.65 / 33,952 · 1.62 / 33,952 (checked) |
