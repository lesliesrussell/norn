# Reference-counting isolation

The input is `bootstrap.norn` from `8eb6b4f` with the later
tail-recursive `out` definition from `ce870e4`. Its SHA-256 is
`ae90b14ddb2ad74362da4b2bac52c83c5c63ef8fe31c95ba35a6398ded011fa8`.
The compiler from `fb346ec` built this source with
`./nornc compiler.norn -o rebuilt.o` and linked it with
`cc -arch arm64 rebuilt.o build/norn-driver.o -o rebuilt`.

Ten alternating native arm64 runs invoked each binary with the same
input and stdout redirected to `/dev/null`. This times source loading,
macro expansion, checking and IR emission, with no assembler or Clang
child. The generated IR compared byte-for-byte.

| Binary with identical compiler algorithm | Median front end and IR |
| --- | ---: |
| Original arena compiler | 0.166 s |
| Arena compiler source rebuilt with the current compiler and runtime | 0.709 s |

The ratio is **4.27×**. Holding the compiler source fixed isolates the
change in generated code and runtime representation from additional
checks added to newer compiler sources. The ratio includes other
runtime and code-generation changes alongside reference counting.

Five runs of the rebuilt source with phase markers gave median CPU
times of about 0.33 s for ownership checking and 0.37 s for LLVM IR
emission. Per run, ownership checking called the list retain and
release paths 27.6 million and 27.7 million times, respectively,
and called the boxing path 12.0 million times. Emission called those
paths 29.6 million, 29.8 million, and 12.1 million times, respectively.
These counters measure calls, including no-op operations on immediate
values; they are not allocation counts.

## Source tree

The input to macros remains `sexp`. After expansion, the compiler lowers
forms into immutable source nodes. Each node contains a discriminated
integer, symbol, subform, or general datum, with a typed sibling link and
source location. Existing syntax accessors read the new tree through
a view. Rewritten branches can share unchanged nodes, and disposal
uses the iterative reference-count queue.

Ten alternating runs used that same source as input to the current
compiler, before and after migrating its source tree.

| Current compiler | Front end and IR | Object build | Peak front-end RSS | Output object | Compiler executable |
| --- | ---: | ---: | ---: | ---: | ---: |
| Mixed source | 0.816 s | 1.429 s | 12.03 MiB | 654,376 B | 675,496 B |
| Source tree | 0.847 s | 1.463 s | 13.63 MiB | 654,376 B | 675,720 B |

The source-tree build was 3.8% slower for front end and IR in this
comparison. Converting the input and using the list-view adapter
does not remove the reference-count work on derived values such as
scopes, signatures and IR fragments. The emitted IR differed only
by the declaration of the internal tree primitive. Both check suites
passed with byte-identical self-rebuilds on both targets.

[Raw timing and profile samples](RC-ISOLATION.txt)
