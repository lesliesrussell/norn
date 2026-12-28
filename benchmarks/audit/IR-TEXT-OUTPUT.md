# IR text output

`tests/owned-arrays.norn` returns the array created by `build-array` to
`exercise-array` and `use-reader`. The test exercises the returned owner
through a move, a read-only borrow, a mutable borrow, and a consuming call.
The cross-target check also runs this fixture on arm64 and x86-64.

The instrumented arm64 compiler built the same input used in the
reference-counting audit. It used `clock()` at entry and exit of the
ownership and LLVM emission phases and counters around `fputs`,
`putchar`, and `printf`. Five alternating runs with and without
suppressing the libc writes and formatting gave these CPU medians.

| Phase | Normal output | Suppressed text writes and formatting |
| --- | ---: | ---: |
| Ownership and type checking | 0.384 s | 0.379 s |
| LLVM IR emission | 0.376 s | 0.362 s |

Each emission made 291,021 fragment or newline calls and 109,746
formatted writes. Suppression saved about 14 ms, or 4% of the emission
phase. The old Lisp emitter walked mixed lists of existing symbols and
integers and repeatedly called checked list operations, predicates, and
output primitives. These operations include reference-count traffic on
the fragment lists. The strings already exist as symbols and literals.
The compiler now emits a fragment list in one runtime call. The common input produces
the same IR apart from the new primitive declaration. A growable buffer would address a small
part of the measured cost.

The timing input is `bootstrap.norn` from `8eb6b4f` with the
tail-recursive `out` definition from `ce870e4` as in the original audit.
Its SHA-256 is
`ae90b14ddb2ad74362da4b2bac52c83c5c63ef8fe31c95ba35a6398ded011fa8`.
`nornc same-input.norn -o output.o` times the build.
`nornc same-input.norn >/dev/null` times the front end and IR generation.
The comparison alternates versions in ten runs each.

| Version | Object build | Front end and IR | Peak MiB | Object bytes |
| --- | ---: | ---: | ---: | ---: |
| Arena | 0.660 s | 0.170 s | 701.64 | 389,488 |
| Before this change | 1.387 s | 0.784 s | 97.50 | 654,376 |
| Fused emitter | 1.354 s | 0.757 s | 97.37 | 654,376 |

The result is 2.05× the arena version and misses the 1.5× target.
Front end and IR time fell by 27 ms. Ownership and type checking alone
account for about 380 ms, and the remaining lowering work still dominates
the measured emission phase.

[Raw measurements](ir-text-output.txt)
