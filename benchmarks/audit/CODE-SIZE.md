# Generated code size

Measurements use native arm64, Apple Clang at `-O3` for LLVM objects,
and the default link command at each revision. The compiler builds that
revision's own `bootstrap.norn`. Hello world uses the same source at both
revisions, `(prin1 "Hello, world!")` followed by `(terpri)`.

| Program | Revision | LLVM IR bytes | Object bytes | Executable bytes |
| --- | --- | ---: | ---: | ---: |
| Compiler | `0c09044` | 4,584,039 | 1,181,760 | 744,472 |
| Compiler | `bf06d28` | 8,077,153 | 2,864,256 | 1,871,976 |
| Compiler | Final | 5,808,986 | 1,472,696 | 882,696 |
| Hello world | `0c09044` | 7,984 | 1,040 | 164,888 |
| Hello world | `bf06d28` | 9,358 | 1,040 | 165,080 |
| Hello world | Final, dead stripped | 9,612 | 1,040 | 35,704 |

The compiler object grew by 1,682,496 bytes. Changing the two mixed
retain and release helpers from always-inline to no-inline on identical
IR cut 1,405,352 bytes. Sharing only release cut 1,020,576 bytes on its
own. Dropping the borrowed definitions and redirecting their calls to
owned definitions cut 453,552 bytes. That last experiment was for size
attribution only because it changes argument ownership.

These measurements overlap. Each duplicated body has inlined
reference changes of its own. For a narrower cleanup estimate, a
separate ablation removed releases of identical SSA roots repeated
across alternative terminal blocks in the same function. This removed
2,980 IR calls and 13,616 object bytes at `0c09044`, and 4,729 calls
and 295,144 object bytes at `bf06d28`. The final compiler's corresponding
numbers were 3,436 calls and 48,848 bytes. These are estimates based on
the optimizer's response to deleting the calls. The ownership-changing
objects were never executed.

## Changes

* Sharing mixed reference operations outside small recursive functions,
  keeping their slow paths cold, and fast dispatch for list views, Lisp
  equality and truth lowered the compiler object to 1,655,432 bytes.
  The matched arena run measured 0.248 s versus 0.173 s, or 1.43×.
  Sharing every mixed operation measured 1.63× even with the runtime
  fast paths and was dropped.

* Scheduling bodies from actual direct calls and function values removed
  unused borrowed and owned entries. The compiler object fell to
  1,633,744 bytes and the IR to about 5.8 MB. The matched benchmark was
  0.246 s versus 0.171 s, or 1.44×. The native benchmark adapters now
  explicitly reference the entries they call from outside the Norn code.

* Dead stripping at link time reduced the hello executable from 165,080
  to 35,704 bytes. It reduced the rebuilt arena benchmark executable
  from 604,520 to 582,976 bytes, and the matched run stayed at 1.43×.
  These savings apply to linked executables.

* Mixed `eql` now returns its boolean directly, avoiding a temporary
  runtime construction scope. With identical IR and dead stripping the
  rebuilt compiler took 0.228 s against the arena's 0.168 s, or 1.36×.
  The preceding binary took 0.248 s in that run.

* Code generation asks LLVM to prioritize size in mixed-data bodies
  outside the small recursive functions. In a prototype this lowered
  the object to 1,460,608 bytes at 1.40× the arena. Functions with
  ordinary return arms can share the enclosing cleanup through a
  join block. This keeps genuine tail calls in their original blocks.
  Unifying the two branch emitters and adding that join brought the
  candidate to 1,472,696 bytes at 1.38×. The join costs about 12 KB in
  the compiler itself. It removes duplicated cleanup at eligible exits
  in generated programs. Two broader cleanup outlining attempts
  increased the compiler object and were dropped.


## Final verification

The compiler object is 1.246× the baseline, below the 1.3× target.
In a focused two-arm function, the join reduced two emitted list
releases to one. Both release arms were ordinary returns.

The final `make bench-arena-rebuild` run measured 0.242 s against
0.193 s, or 1.26×. The locked input and its 1,707,301-byte output
were unchanged. An additional interleaved run measured 0.275 s for
`bf06d28` and 0.239 s for the final version on that same input,
a 13% improvement.

The borrowing regression exercises both a typed list and a mixed list.
It passes an existing list while a callback clears and replaces the
original binding, recurses through read-only borrowers, and covers
success and early failure during argument evaluation through `try`.
The test runs with the counted debug runtime and under sanitizers.

In ten interleaved native arm64 runs, the arithmetic, array sum, sort,
and matrix kernels differed from `bf06d28` by at most 0.6% at their fixed
input sizes. Their median times in microseconds were 110.64 → 110.95,
44.48 → 44.44, 6.35 → 6.39, and 15.73 → 15.80 respectively.

Both `make check` and `make check-debug` passed, including byte-for-byte
rebuilds on arm64 and x86-64.

## Loop-scoped reference counting

The compiler applies the same 128-node syntax budget to recursive
bodies and to the lowered jump-loop body. `loop`, `dotimes`, `dolist`,
and jump-only local functions all lower to that form. Enclosing code
keeps its own inlining choice, which the compiler restores when it
leaves the body. The policy uses structure and size, with no special
cases for named benchmarks or library functions.

Native arm64 medians from ten interleaved runs against `055f650`.
Objects are the Norn-generated Mach-O objects, including any small
benchmark adapter in the same module.

| Workload | Before µs | Before object bytes | After µs | After object bytes | Change |
| --- | ---: | ---: | ---: | ---: | ---: |
| list build | 60.8125 | 3,272 | 60.9953 | 3,272 | +0.30% |
| list sum (consuming) | 91.2482 | 3,272 | 91.6849 | 3,272 | +0.48% |
| list free | 88.4930 | 3,272 | 88.8402 | 3,272 | +0.39% |
| mixed loop | 932.1752 | 5,248 | 974.9952 | 7,552 | +4.59% |
| pattern matcher | 0.3633 | 4,416 | 0.3654 | 4,416 | +0.58% |
| query DSL | 0.8010 | 7,048 | 0.8012 | 7,048 | +0.03% |

The list workload builds 10,000 fixnum cells. Its sum consumes the
spine, so the free phase measures release of a second 10,000-cell list
and excludes construction from its timing. The mixed accumulator uses
the existing loop fixture with 10,000 inputs. The pattern matcher and
query run the original example sources, with output sent to
`/dev/null` during timing and checked separately. To rerun, pass a
directory containing the baseline `nornc` to
`python3 benchmarks/audit/loop_policy.py` from a built working tree.

The locked arena benchmark still emitted byte-identical IR, at
0.238 s versus 0.189 s for the arena (1.26×). The compiler object
was 1,473,440 bytes.

None of the workloads exceeded 5%. The mixed loop was closest.
An isolated ten-run repeat put it at +4.28%, with the same object sizes.
