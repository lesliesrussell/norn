# Reference counting preparation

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

## Compiler baseline

Before reference-counting changes, three native arm64 self-builds from
`bootstrap.norn` to a Mach-O object took 0.645, 0.641, and 0.636 seconds.
The median was **0.641 seconds**. Peak child RSS, measured with Darwin
`wait4`, was **702.14 MiB**. The timed commands read the same source and
used the system Clang at `-O3`.

## Representation question

`(to-sexp 9223372036854775807)` calls `nr_integer`, which currently allocates
an arena box. The ABI preserves all signed 64-bit fixnums and also uses the
same one-word `sexp` representation for other kinds. An immediate tag cannot
represent all those fixnums in that word. The ownership rule needs to clarify
whether the heap box is counted separately from its uncounted integer
payload. Counting the box preserves both the range and the one-word ABI.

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
