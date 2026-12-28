# Compiler frame-slot migration

The native compiler now stores frame slot descriptors as an
`ir-frame-slot` union. Word slots contain an `ir-word-slot` struct with
two unboxed fixnums. Owner slots use the other case. The compiler
renders the descriptors through an exhaustive match. The C seed reader
uses its list representation to start the build. The seed emitter's
output and the subsequent native generations use the typed descriptors.

The arm64 before-and-after comparison uses the exact bytes of
`bootstrap.norn` from the text-output checkpoint `1d64775`. Its SHA-256
is `e540210632883b6cc5270f2994fdd1575bec1b488c23670d956982eebbd95beb`.
The after compiler also builds the current, larger source as a separate
measurement. Each row reports ten samples, with compiler order
alternated. Object builds use `nornc input.norn -o output.o`. Front-end
timing uses `nornc input.norn >/dev/null`. Peak memory is the process
peak RSS reported by Darwin `wait4`. The before-and-after numbers
include the new type and pattern machinery as well as the migration.

| Compiler and input | Object build | Front end and IR | Peak MiB | Output object bytes | Compiler executable bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| Text checkpoint, shared source | 2.090 s | 1.284 s | 122.77 | 868,816 | 555,640 |
| Aggregates, shared source | 2.179 s | 1.374 s | 122.48 | 868,816 | 657,880 |
| Aggregates, its own source | 2.788 s | 1.853 s | 136.11 | 996,096 | 657,880 |

On the shared input, build time increased by 4.3% and front-end and IR
time increased by 7.0%. Peak RSS changed by less than 1%. Output object
size stayed at 868,816 bytes, and the compiler executable grew by 18.4%.

`make check` and `make check-debug` both passed with byte-identical
arm64 and x86-64 compiler rebuilds. The aggregate fixture checks 100
million tail calls from a match and drops a 200,000-node recursive
union on a 256 KiB stack. The debug runtime reports outstanding
record references as failures.

[Raw measurements](aggregates.txt)
