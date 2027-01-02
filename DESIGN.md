# Norn calling convention and source data

Each function value has one entry point. Arguments and results are machine words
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

The native compiler uses the expected type to choose the representation
of quoted lists. A quote with no expected type uses a typed spine when
its elements share a supported type and a mixed spine otherwise. Each
representation is emitted as an immutable constant. Typed constant
cells use a reserved metadata value that retains, releases, and tail
transfers recognize without writing to the cell. Macro evaluation
continues to use mixed syntax values.

The everyday list library specializes one definition per operation.
Specialization resolves the element type and its corresponding spine
representation together. This permits a typed traversal and a mixed
traversal to use the same body, including when sorting lists of runs or
appending lists of lists. Callback types come from the inputs and any
declared signature. The result of a mapping determines its element
type, and suffix operations keep the original spine. Only requested
instances are lowered. Private dependencies use reserved symbol names
that source code cannot spell.

For `reduce` with the built-in `#+` or `#*` and a homogeneous fixnum or
float accumulator and list, the compiler can emit a direct arithmetic
loop. It reuses one generated helper per operator and type, for at most
four helpers per program. The loop retains left-to-right accumulation
and checked fixnum arithmetic. User-defined and runtime-supplied
callbacks continue through the generic reducer.

The callee owns every argument and releases it. A caller forwards its own
reference at last use. It retains a value before passing it if it still
needs an independent reference. Before a tail call the caller releases
everything it owns except references transferred to the callee. No cleanup
runs after a tail call. Releasing long or deeply nested data uses constant
call stack space.

On macOS, generated non-tail calls to Norn functions check the current
thread's native stack budget. The check reserves 32 KiB for the next frame
and error handling. Exhausting that budget reports a runtime error. Tail
transfers reuse the caller's stack space and skip the check. The reserve
covers ordinary call frames. Exceptionally large native frames can still
hit the OS guard page.

The two-argument mixed call to `append` can also be used from a function
with an undeclared result. In v0.2.0 the binary primitive produced a boxed
value in this context. The variadic library implementation returns a raw
mixed-list word, so this call site boxes the result at the boundary.

The arena rebuild benchmark compiles its archived source unchanged and
checks byte-identical emitted IR. Its rebuilt driver uses the archived
macro source with the current runtime ABI. The array benchmark requests
each kernel by name and reads the generated entry from its closure.

Lowering a loop to jumps does not grant it the small recursive
function's reference-count inlining policy. The loop keeps the shared
count paths it would use in its enclosing context. Applying the same
inlining budget to jump loops made the mixed-list accumulator 4.59%
slower and grew its object from 5,248 to 7,552 bytes (44%). An isolated
repeat measured a 4.28% slowdown, and the typed list phases, pattern
matcher, and query DSL showed no benefit. Revisit this policy only
with new evidence from real Norn programs. The benchmark and its
measurements are in [the code size audit](benchmarks/audit/CODE-SIZE.md).

The compiler can generate a private direct-call variant that borrows
read-only counted parameters. The caller keeps the loan alive throughout
that call. A direct tail call can use the variant when each loan already
outlives the current frame. Otherwise it uses the owned entry, which
allows the caller to finish cleanup before transferring control.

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

## Owned arrays

An `(array-of T)` is a mutable contiguous array with exactly one owner.
Each element is a machine word in the representation of `T`. A fixnum
uses a plain signed 64-bit word. Reference-counted elements are retained
by the array and released when replaced or when the array is destroyed.
An array cannot be an element type and cannot appear inside a list, a
`sexp`, or a closure.

`(make-array size :element-type 'fixnum :initial-element value)`
creates an owner. The element type is a literal type specifier.
Fixnums and floats default to zero if the initializer is omitted. Other
element types require an initializer. Construction evaluates the size and
initializer once and checks the size before allocation. `length`
returns the fixed length. `(aref array index)` reads an element and
`(setf (aref array index) value)` replaces one. Both reject negative
indices and indices at or beyond the length. Reading a reference-counted
element obtains a reference independent of the array.

An array parameter is a read-only borrow by default. A parameter written
`(mut a)` receives an exclusive mutable borrow, and `(move a)` receives
ownership. Corresponding function parameter types are
`(array-of T)`, `(mut (array-of T))`, and `(move (array-of T))`.
Callers mark the actual argument with `mut` or `move` when required.
These signatures match exactly, including through function values.

A `let*` initializer or function return transfers an array owner.
Using a binding after it transfers its array is a compile-time error.
A borrow cannot be returned, stored, captured, or moved. A mutable borrow
excludes every other use of its owner for the duration of the borrow,
including conflicting call arguments. Shared read-only borrows may
coexist.

A tail call may forward a received borrow or transfer an owner. A tail
call cannot borrow a local owner. Move the owner into a consuming
parameter, or call the borrowing function outside tail position so the
owner stays live. Every owned array is released on scope exit and on
early exit. Cleanup for a tail call occurs before the jump, after its
argument values have been computed.

Owned bindings are lexical. Assigning an array into another binding or a
global is rejected. A loop may allocate and consume arrays within an
iteration. An array already in scope at loop entry must still be owned
on any path that jumps back to the next iteration.

The compiler tracks an owned array's address separately from its cleanup
slot. The address is immutable, even when the elements change. Fixed
stack slots are allocated once per function invocation and reused across
local jumps. The length of a freshly constructed array is the checked
constructor length. For an array parameter, the compiler reads the
length once. LLVM may use those values to prove an access is in bounds.
A runtime cleanup chain links active slots so fatal errors drop
their arrays, including an argument prepared for a call that never starts.

### Native float64 matrix multiplication

NornPy calls an internal, typed `%try-f64-gemm` operation on contiguous
row-major storage. It takes two read-only float array borrows, one
exclusive mutable float array borrow, and three fixnum dimensions
in rows, inner, columns order. The ordinary array ownership checker
rejects overlapping mutable borrows. The runtime validates dimensions
and flat storage lengths and checks that the output owner differs
from both inputs.

On macOS the runtime resolves Accelerate's legacy `cblas_dgemm` once,
on demand. Inputs and output use the original array payload addresses.
The library call completes before any borrow ends. The adapter uses
`alpha = 1`, `beta = 0`, and the row-major layout. An empty inner
dimension fills the output with positive zero. If Accelerate is
unavailable or its integer dimension limit is exceeded, the operation
returns false and leaves the output alone. NornPy then runs the scalar
kernel. Set `NORN_DISABLE_ACCELERATE=1` before launching a program to
select the fallback for testing. Different accumulation orders can
round differently.

The [NornPy package](https://github.com/lesliesrussell/nornpy) owns the
public shape, indexing, and matrix operations. Results and methodology
are in the [numerical testing report](NUMERICAL-REPORT.md).

The internal `%try-f64-softmax` operation uses the same checked array
borrows for a row-wise softmax. It takes the read-only input, exclusive
output, row count, and column count. On macOS the runtime resolves the
Accelerate reduction, vector arithmetic, and exponential functions on
demand, and writes directly into the caller's output. The operation
returns false when the backend is disabled or unavailable, so the
package can run the Norn implementation. Empty output succeeds
without loading the framework.

## Structs and unions

`(defstruct point (x fixnum) (y fixnum))` declares a nominal type
`point`. It defines a positional constructor `make-point`, field readers
`point-x` and `point-y`, and a predicate `point-p`. A copy such as
`(copy-point p :y 9)` replaces named fields. Replacement values are
evaluated once in source order. If the copy operation owns the only
reference, it reuses the object. Otherwise it allocates a new object.

`(defunion shape (circle (r fixnum)) (rect (w fixnum) (h fixnum)))`
declares a nominal type with a closed set of cases. Constructors are
`make-circle` and `make-rect`. A declaration name can include type
parameters, as in `(defunion (option element) (none) (some (value element)))`.
Write `(option fixnum)` for an instance. Generic constructors infer
their type arguments from their field values first. Remaining type
arguments come from a declared parameter, return, field, or variable
type, then from other uses of the same binding in the top-level
function. All inferred types must agree with the declared field types.
A constructor with unresolved type arguments reports how to supply
them. An explicit literal type list before the field values remains
valid, as in `(make-some (fixnum) 12)`. The constructor's field arity
distinguishes this syntax from an inferred call whose first field is a
list expression. Match bindings get their types from the corresponding
fields of the matched type, including concretely instantiated fields
and nested patterns.

Fields are immutable and stored in their statically known word
representation. Arrays and buffers cannot be fields. A record owns its
counted fields. Releasing records and their fields uses the shared
iterative reference-count work queue. Shared records cannot introduce
cycles through a mutable captured binding. Printing shows the type, case
when applicable, and field names and values.

`match` is a macro. Patterns include a case with positional subpatterns,
`(var name)`, literals, and `_`. A clause may have `:when guard` before
its body. The macro builds case dispatch and ordinary branches for
guards and nested patterns. Type checking validates case names and
coverage in the core union dispatch. A case counts as covered only when
an unguarded clause handles every value of that case. An explicit
default handles the remaining cases. The dispatch retains the tail
position of each clause body.

`(checked-record (option fixnum) value)` extracts a record from a
`sexp` after checking its exact type, including its generic arguments.
The C seed reader uses list descriptors for compiler frame slots.
The compiler it produces, and subsequent native generations, compile
the frame-slot structs and union through the ordinary native path.

## Compiler source tree

The reader and macro interpreter exchange ordinary `sexp` values.
After expansion, the compiler lowers list syntax to internal tree
nodes. Each node carries a source location, a word-sized discriminated
child, and a typed sibling link. Nested forms use tree children;
integer and symbol children have their own representations. The
compiler's existing list operations can read this tree through a
view. They do not reconstruct the mixed lists. Subsequent rewrites
can share existing tree nodes. The tree owns its links and releases
them through the iterative reference-count work queue.

## Typed errors and files

A function that can fail declares its error union in its function type,
for example `(function (string) string :fails io-error)`. The result
type describes the success value. A failing function returns a status
word and a value word, with the status selecting the result or error
type. The error union is part of the exact function signature.

`(fail error)` returns the declared error. `(try call)` extracts the
success value or returns the error to the caller. A failing call must
be used through `try` or `handle`. At top level, `try` reports an
unhandled error with its union case, fields, and source location and
exits nonzero. In an ordinary function, `try` requires a declared error
union. If that union differs from the callee's, a single case with the
callee error union as its only field permits automatic wrapping. When
there is no unique such case, use `handle` to convert the error explicitly.

`(handle call ((case (var field)) ... ) ...)` matches the error with
the same patterns, guards, and exhaustive coverage as `match`. On
success it yields the call's success value. A handler branch yields
the same result type or exits via another control path.

Failure is a normal return. Both success and failure release the
owners that leave scope. A tail-position `try` makes a tail call
when the callee's success and error types match the enclosing
function's exactly. Wrapping an error requires work after the call.
Array bounds errors and arithmetic overflow remain fatal.

`file` is a unique owned resource. A file parameter borrows by default;
`(mut file)` and `(move file)` mark mutable borrows and transfers in a
function type. Formal parameters and arguments use the same markers as
arrays. A file cannot be stored in shared data, returned while borrowed,
or captured. Scope exit closes owned files. An explicit close consumes
the file and can return an I/O error. Cleanup closes any remaining
owned files during a fatal runtime error.

`(open path)` opens a text file for reading. A literal `:write` or
`:append` mode opens it for output. `(read (mut stream))` reads
remaining text and `(write (mut stream) text)` returns bytes written.
`(close (move stream))` closes it. These operations can fail with
`io-error`. The existing zero-argument `read` still reads a Lisp
form. `(standard-input)` and `(standard-output)` are process-owned
streams usable directly within the `mut` marker of a read or write.
`(command-line-arguments)` yields a list of strings after the
executable name.

The standard error union is `(defunion io-error
(io-failure (operation symbol) (code fixnum)))`. A read at end of
file succeeds with the empty string. File reads and writes preserve zero bytes.
File paths containing a zero byte fail with an I/O error before the OS call.

### Bounded line input

`(read-line (mut stream) max-bytes)` consumes one raw line. Its success
type is `(option string)`. A clean end of file returns `none`. An empty
line returns `some` with an empty string. An unterminated final line is
returned normally. The returned string excludes LF and preserves all
other bytes, including CR and zero bytes. The call does not wait for
input beyond the line's LF.

The byte limit is a nonnegative fixnum and counts bytes before LF.
An invalid limit fails with `invalid-line-limit` without consuming input.
A line above the limit is consumed through LF or EOF and fails with
`line-too-long`. The next call can read the next line. The failure type
is `data-error`, with the file and starting line. The operation shares
the buffered input cursor with the typed readers. It does not apply
their whitespace, comment, or string escape rules.

## Immutable strings

A Norn string stores its byte length and payload. Heap strings carry a length
header in their reference-counted box, and LLVM emits static strings with the
same header followed by their literal bytes. Static and C-supplied strings
enter through the aligned or counted constructors. A trailing zero byte is
kept for C interoperability, outside the counted payload. It does not end a
Norn string. The literal reader and printer, comparison, and file reads and
writes use the full counted payload. Command-line arguments are copied from
C strings and then used as counted Norn values.

`length` returns a string's stored length in constant time. `string-byte`
returns an unsigned byte as a fixnum. `subseq` copies a half-open range into a
new string, with the end defaulting to the stored length. Lengths, indices and
ranges count UTF-8 bytes, so a range may split a multibyte character. Invalid
indices or ranges stop with a bounds diagnostic. `join-strings` walks a
`(list-of string)` to size the result, then copies into a single allocation.

`integer-to-string` writes a signed decimal fixnum. `parse-integer` accepts
only an optional sign followed by one or more decimal digits that fit in a
signed 64-bit integer. Whitespace and trailing bytes are rejected. Its
`:fails parse-integer-error` union has `invalid-integer` and
`integer-out-of-range` cases, each carrying the original text.

## Numbers

Integers are signed 64-bit values. Floats are IEEE 754 binary64 values.
Typed code carries the float bits in one machine word, including when the
word is stored in a list, array, aggregate, closure, or generic instance.
A float in a `sexp` has a counted box. Generic list operations use the
same element storage and specialization rules as for other word types.

A finite float token has an optional sign, decimal digits, and a decimal
point with digits after it, a decimal exponent, or both. Exponents use
`e` or `E` followed by an optional sign and digits. For example, `3.14`,
`-0.5`, `1e5`, and `2.5e-3` are floats. A decimal point requires digits
on both sides. The spellings `+inf.0`, `-inf.0`, and `+nan.0` represent
infinities and a canonical quiet NaN. The sign and payload of a NaN are
outside the text round-trip contract.

The source and data readers reject unsupported numeric-looking tokens such
as `1/2`, `.5`, and `.5.`, with the input path, line, and complete token.
Integer overflow has its own diagnostic. The names `1+`, `1-`, `+`, `-`,
and `...` remain symbols. Vertical bars escape number spellings when a
symbol is intended. The symbol printer uses the same grammar.

Arithmetic and comparison arguments are evaluated once from left to right.
Integer-only addition, subtraction, multiplication, and comparisons use
their original checked integer operations. If any operand is a float,
integer operands are converted to binary64 for the operation. Float
division uses `/`. Division with two integer operands is a compile error
that suggests `truncate` for an integer quotient or `float` for promotion.
Float arithmetic follows IEEE overflow, underflow, and division-by-zero
behavior. The compiler emits no fast-math flags.

`=`, `<`, `<=`, `>`, and `>=` are false for a pair containing NaN.
`/=` treats a NaN as unequal to any float, including itself. Float `eql`
uses numeric equality between floats. It treats both signed zeros as
equal and returns false for NaNs. The stable list sort uses the supplied
predicate. With `#'<`, signed zeros are ties and comparisons involving
NaNs are unordered. Use a predicate that explicitly places NaNs to obtain
a sorted sequence containing them.

`floatp` recognizes floats and `float` converts an integer or returns its
float argument. `min`, `max`, `abs`, `zerop`, `plusp`, `minusp`, `1+`,
`1-`, `incf`, and `decf` accept floats. Minimum and maximum propagate
NaN. `sqrt`, `expt`, `exp`, `log`, `sin`, `cos`, `tan`, and `atan` use
binary64 math. `truncate`, `floor`, `ceiling`, and `round` return signed
64-bit integers. They stop on a nonfinite or out-of-range result, and
`round` breaks halfway ties toward the even integer.

The printer and `float-to-string` use the shortest decimal spelling that
round-trips to the same finite binary64 bits, preserving negative zero.
An exponent or a decimal point keeps the output distinguishable from an
integer, including `3.0` and `-0.0`. `parse-float` requires one complete
float token and has a typed failure for invalid text. `read-float` streams
one float from a typed input and uses the typed reader's error channel.

## Typed data input

The streaming operations `read-fixnum`, `read-string`, `enter-list`,
`leave-list`, and `data-end-p` take one mutable file borrow, including
`(mut (standard-input))`. All can fail with the built-in union
`data-error`, whose `data-failure` case contains `file` (string), `line`
(fixnum, starting at one), and `reason` (symbol). Redirected standard
input is named `<stdin>`. Use `try` or an exhaustive `handle`.

The operations accept the same whitespace, line comments, decimal fixnums,
quoted strings, and parenthesis syntax as the Lisp reader. They stream typed
values directly. Entering or leaving a list consumes its delimiter and
returns true. Lists may nest. An unmatched close, unexpected EOF inside a
list, non-fixnum input, integers outside the signed 64-bit range, unterminated
strings, and I/O errors are failures. Quoted strings may contain zero bytes.
`data-end-p` skips whitespace and comments, returns true at top-level EOF,
and reports EOF inside an open list.
A failed operation does not rewind the file. Closing or dropping a file
releases its reader state even if a list is still open.
