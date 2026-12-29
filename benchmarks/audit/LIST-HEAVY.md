# List-heavy compiler benchmark

`make bench-arena-rebuild` builds the archived `8eb6b4f` compiler and
rebuilds its source with the current compiler. It uses the byte-for-byte
input from the previous audit, with the already-recorded `out` fix from
`ce870e4`. The runner verifies the input SHA-256 and compares the complete
IR from both executables before taking ten alternating front-end and IR
samples. Neither measured process invokes Clang.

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
