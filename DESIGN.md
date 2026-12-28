# Norn calling convention and source data

Each function has one entry point. Arguments and results are machine words
whose representation follows the static signature. A word of type `sexp`
is tagged. A function stored in a `sexp` retains its signature.

Function signatures must match exactly. A mismatched signature requires a
source-level wrapping lambda. Extracting a function from a `sexp` checks its
exact signature. A call is in tail position only when its result can be returned directly.

A list predicate on a `sexp` narrows it to `(list-of sexp)`, sharing the
original list spine. This is the type of source lists in the compiler.
`checked-list` explicitly converts a `sexp` to a new list in the requested
concrete representation. It checks every element and reports the index path
of a mismatch. Converting a mixed list back to a `sexp` shares its spine.

A function type can end its parameter list with `&rest T`. Fixed arguments
come first, followed by one machine word of type `(list-of T)`. The caller
checks the extra arguments and builds this list, passing the empty list when
there are none. The ABI carries no argument count for rest arguments.
`apply` passes the final list directly when its type matches and prepends any
leading rest arguments. Direct calls to known variadic functions may avoid
materializing the list as an optimization.

`#'list` has type `(function (&rest T) (list-of T))` and returns the rest
list it receives. The compiler infers `T` from use and asks for a declaration
if it cannot infer it.


## Automatic widening

When an argument or a declared `let*` binding expects `sexp`, a fixnum,
boolean, symbol, string, or `(list-of sexp)` widens automatically. The same
rule applies to individual rest arguments. A mixed-list widening shares its
spine. Argument widening is complete before the call and preserves tail
position.

Narrowing from `sexp` requires a predicate check. Concrete lists such as
`(list-of fixnum)` require an explicit conversion to `sexp`. Function
signatures never convert automatically. A tail call never widens its return
value. Use a matching declaration or write `to-sexp` explicitly, which puts
the call outside tail position.

List construction infers a shared element type from arguments of one type.
When the argument types differ, the element type is `sexp` if each argument
can widen to it. Otherwise the compiler reports a type error. For example,
`(list 1 2)` has type `(list-of fixnum)` and `(list 1 'a nil)` has type
`(list-of sexp)`. If a later checked conversion of a mixed list fails, the
diagnostic identifies the offending element.

## Native lowering

Norn procedures use LLVM `tailcc` with a separate environment pointer and
one direct machine-word argument per parameter. A rest list is one of those
words. A closure allocates its captures at construction, and calls pass
the stored environment pointer. Internal tail edges use `musttail`, including
indirect edges and calls between different parameter counts. C entry points
and runtime helpers use the platform C convention.

Integer arithmetic lowers through LLVM signed overflow intrinsics. Overflow
branches call the runtime error handler. Tagged source values and list
storage are still arena allocated.
