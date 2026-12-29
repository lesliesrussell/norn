# Stage 3 representation inventory

## Before the audit

- The reader, quoted syntax, macro evaluator, and private C bootstrap use
  tagged `Value` records. Mixed source data has to keep its tag.
- The native fallback emitter used `Value *` for every expression result.
  Its literal constructors allocated boxes. Its local lookup boxed the
  result, the environment stored a tagged value, and the global slots
  stored box pointers.
- Native fallback calls stored box pointers in the argument vector. The
  generic dispatcher returned a box, including for arithmetic and predicates.
  Tail transfers copied pointers into the reusable outgoing argument buffer.
- Closures from the fallback path used a boxed function handle and a chain of
  tagged environment slots. Their parameters and results crossed the boxed
  call interface.
- Every list used `Pair` with tagged head and tail fields. This made even the
  fully integer list workload retain tags and allocate on traversal.
- Only eligible all-scalar workers operated on untagged integer and boolean
  words. Their public ABI adapters unboxed parameters and boxed results.

## After the changes

- The reader, syntax, macro evaluator, and private C bootstrap still use
  `Value` records. These are mixed S-expressions.
- The word emitter handles integer, boolean, symbol, string, mixed-list
  pointers, and statically typed list pointers. Compatible direct calls use
  word arguments and results. A guarded projection from a `sexp` unboxes
  the selected word.
- `(list-of type)` uses two-word nodes, with a raw element and a next pointer.
  Boxing it for a mixed consumer creates a view of the same nodes.
  The original unannotated-element `list` type still stores mixed
  `sexp` elements. Its integer constructor writes the element into the
  node without a separately allocated intermediate box.
- Supported closures capture raw words and have a raw indirect entry point.
  The same closure can be boxed at the mixed ABI boundary.
- The native fallback remains for unannotated or unsupported code. It still
  boxes literals, lookup results, generic call arguments and return values,
  global values, primitive results, and closure handles and environments.
  A typed function that cannot use the word emitter still takes this path.
  Generic dispatch and calls from boxed code into a word worker still cross
  boxed ABI adapters. Function-typed parameters of higher-order functions
  can still use the fallback.
- The map regression deliberately uses the mixed `list`/function interface
  for all three instantiations. It verifies one implementation across
  integers, strings and nested lists, with predicates before projection.
  It does not verify unboxed parametric polymorphism.

The assembly regressions enforce unboxed list elements and closure bodies
on the tested word paths. They do not establish the global
“only `sexp` is boxed” property.

## Part A update

An `ftype` with `forall` can be instantiated explicitly with
`(specialize name (type ...))`. The front end rewrites each requested concrete
instance to an ordinary typed definition and reuses it when the same type
tuple appears again. Specializations have native word entries and no boxed
entry. The assembly regression covers integer, string, and nested-list
instances of one map definition, with a repeated integer instantiation.
Typed locals and mutable captures can also use word cells in the arena.

A whole-compiler gate would still fail. For example, this otherwise fully
declared function still emits `_nr_bind`, `_nr_local`, and the generic
`_nr_apply` path:

```lisp
(declaim (ftype (function ((function (fixnum) fixnum) fixnum) fixnum)
                apply-one))
(defun apply-one (f n) (funcall f n))
```

An ordinary typed callback can come from an implementation that still has
only the boxed entry. The type checker currently knows the callback's
signature but cannot guarantee the representation of its entry point.
Requiring a native entry without resolving that mismatch would reject
accepted calls. An adapter that performs return conversion after a call
also has to preserve constant stack space across alternating tail calls.
The specialization regression does not establish the whole-compiler
invariant.

## Single-entry ABI checkpoint

Both native emitters now generate one callable entry per function. That
entry receives a vector of machine words and a capture pointer. Generated
closures retain a signature descriptor. Concrete higher-order parameters
can use the word path, and the explicit `function-to-sexp` and
`sexp-to-function` forms preserve and check the exact signature at a mixed
boundary. The old per-function boxed adapters are gone.

The older sexp lowering can still reach a word function through the centralized
`apply_from_sexp` compatibility path. That path can convert arguments and
results implicitly. The macro interpreter also still has its tagged
evaluation interface.

`just check` includes the `apply-one` regression, dynamic signature
rejection, and 100 million alternating indirect calls with a 256 KiB stack.
It verifies the byte-for-byte native rebuild. The additional
`just check-word-abi` gate audits concrete declarations across the compiler
source. It fails on `checked-list`, whose declared list result still uses
the sexp lowering. A `consp` test on a mixed value can succeed for a plain
pair or a typed-list view, and the word emitter lacks a representation-safe
lowering of that distinction. LLVM has not started.
