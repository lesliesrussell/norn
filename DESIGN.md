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
branches call the runtime error handler. Lists, closures, and tagged heap
values use the reference rules below.

## Reference counting

Lists, strings, closures, and heap values inside `sexp` are counted.
Integers, booleans, symbols, and constants are uncounted. Counts are
non-atomic because Norn has no threads. Quoted literals and named function
descriptors are immutable program constants. Symbols are interned until
process exit. Macro expansion owns its temporary construction references
until it transfers the result.

The callee owns every argument and releases it. A caller forwards its own
reference at last use. It retains a value before passing it if it still
needs an independent reference. Before a tail call the caller releases
everything it owns except references transferred to the callee. No cleanup
runs after a tail call. Releasing long or deeply nested data uses constant
call stack space.

A captured variable that is also assigned cannot hold a function, a
`sexp`, or a type that can contain either. The diagnostic identifies the
binding and suggests passing the changing value explicitly or using a
type that cannot form a cycle. A local recursive function cannot own a
counted reference to itself.

Cancel matched retains and releases when the compiler can prove the
reference stays live. Reuse a uniquely owned list cell when it can supply
the next cell without changing a shared value.

Debug builds account for live objects and detect double frees and reads of
freed objects. Tests require zero live counted objects at exit, including
error paths, macros, `apply`, closures, and shared lists. Stress tests cover
a ten-million-node list and 100 million allocating tail calls in constant
memory.

### Integers in mixed data

Typed fixnums are plain 64-bit words and are never boxed or counted.
A `sexp` integer that fits beside its tag is stored inline, with no
allocation or count. Larger integers use immutable counted boxes that
follow the same ownership rules as other counted values. Extraction copies
out the integer and releases the box at last use. The representation is
unobservable through `eq`, `eql`, `equal`, printing, and predicates. Debug
builds count live integer boxes.

### Iteration

A `labels` form can define one fixed-arity local function with direct
tail calls. The expansion checks uses in the entry and function body,
including calls in conditional branches. The compiler evaluates jump
arguments in order and updates the local function's parameters together.
The backend emits a branch within the enclosing function and releases
iteration-local values before jumping.

`Loop while … do`, `dotimes`, and `dolist` expand to this form. Their
outer variables stay in their lexical scope. An ordinary closure
constructed inside a loop remains subject to the captured-variable
rule. Automatic conversion of existing first-class lambda bindings
and mutually recursive local functions is outside this lowering.

Production allocation has no live-object registry. Debug builds track
allocations and check outstanding references. Production keeps separate
bounded free lists for 24-byte runtime cells and 112-byte syntax cells.
Typed and mixed runtime lists share the 24-byte free list. Only cells
whose count reached zero enter a free list.
