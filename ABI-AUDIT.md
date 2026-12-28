# Compiler ABI audit

Run the diagnostic pass against the compiler source.

```sh
NORN_ABI_AUDIT=1 ./nornc bootstrap.norn >/dev/null 2>abi-mismatches.txt
```

The audit reports expected and actual types and exits unsuccessfully if it
finds a mismatch. It traverses the arguments of rejected direct calls so it
can still report mismatches inside those arguments. The bootstrap executable
used for the initial diagnostic runs still contained the compatibility
dispatcher. The audit rejected those calls in the program being diagnosed.
A separately linked strict runtime verified the byte-for-byte self-build
before the compatibility dispatcher was removed. The audit now also runs
as part of `make check` with the dispatcher absent.

| Group | Reported mismatches |
| --- | ---: |
| Initial direct-call audit | 273 |
| No-copy conversions at mixed-data helper arguments | 136 |
| No-copy conversions at mixed-data bindings and predicates | 105 |

The initial report is in `abi-mismatches-baseline.txt`. The report after the
list view groups is in `abi-mismatches-list-views.txt`.

Moving arity and length comparisons into typed expressions reduced the
total from 105 to 90. See `abi-mismatches-comparisons.txt`.

Explicit conversions for assembly labels and additional source list paths
reduced the direct-call total from 90 to 64. Extending the audit to inspect
named function values and declared entry points raised the measured total to
65. The additional diagnostic was a list-length call introduced by the audit
itself while it constructed the diagnostic’s actual signature.

Giving the diagnostic arity helper an integer parameter and a mixed-list
result, and keeping the associated length arithmetic typed, reduced the
total from 65 to 62.

Automatic argument widening and typed list lowering reduced the next
direct-call audit from 62 to 40. See `abi-mismatches-widening.txt`.

Keeping lookup results and definition arity checks in typed expressions
reduced the total from 40 to 35. Reading existing mixed-data globals from
typed expressions brought it to 34. Moving variable lookup and operand
emission into one typed expression brought it to 32.

Typed call-frame, closure, assignment, and entry-point emission reduced the
remaining audit batches from 32 to 30, 28, 27, 26, 21, 12, then zero. The
compiler rebuilt byte-for-byte with a diagnostic runtime that rejected
conversion dispatch. The conversion dispatcher was then removed from the
runtime source, and the full suite was used to identify user-program call
sites still emitted using the legacy convention.


The final audit reports zero mismatches. The test suite preserves the original
Common Lisp first-class list test. The typed-list, specialization, and
checked-list fixtures now explicitly convert concrete lists when embedding
them in `sexp` aggregate output. Their original expected output and typed-worker
assembly assertions are unchanged.
