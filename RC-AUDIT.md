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
