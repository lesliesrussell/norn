# Compiler optimization notes

## Arithmetic reduce

A direct call to `reduce` with the built-in `#+` or `#*` can use a
specialized loop when the list and accumulator are both fixnum or
both float. The compiler emits at most four reusable helpers per
program. Other callbacks continue through the generic reducer.
The specialized loop preserves left-to-right accumulation, empty-list
identities, and checked integer overflow.

On an Apple Silicon MacBook Air, 512 calls to `reduce #'+` over the
same 256-element fixnum list took a median of **855 µs before** and
**337 µs after**, a **2.54× throughput gain** over five paired trials.
Each call used an explicit initial value. Timing excluded process
startup and construction of the input list. Both builds returned the
same accumulated result. The native executable went from 71,208 to
70,936 bytes, a reduction of 272 bytes. The optimized fixture emitted
no call to the runtime callback dispatcher. These figures describe
this arithmetic workload.

## Bounds and emitter bookkeeping

The compiler now declares the runtime's fatal scalar error as
non-returning in LLVM IR. The optimizer can follow the fact that
a loop is reachable only after its explicit shape check succeeds.
In the IR audit this eliminated the redundant destination check
in a copy that first verifies equal lengths. The destination check
for separately sized arrays survived. Alternate loops that removed
more checks did not improve the measured NornPy bias and ReLU
kernel enough to change the library.

Typed emitter records distinguish owned from borrowed function
entries and reference-counted cleanup values from resource owners.
Focused borrowed-call, callback, and effects fixtures produced
identical LLVM IR across the bookkeeping refactors. These changes
are about making compiler invariants explicit. They carry no
compile-time speed claim.
