# Norn

Norn is a self-hosting compiler for a small Common Lisp-style language. Before 1.0, any release may change the language.

## Install with Homebrew

On macOS, install the Xcode Command Line Tools and use the
[Norn Homebrew tap](https://github.com/lesliesrussell/homebrew-norn).

```sh
brew tap lesliesrussell/norn
brew trust --formula lesliesrussell/norn/norn
brew install lesliesrussell/norn/norn
norn --version
nornc --version
```

The trust step applies to Homebrew versions that require explicit trust for
third-party formulae. The formula installs `norn` and `nornc` and keeps
the matching runtime in its private `libexec` directory. It currently
builds a pinned development snapshot from this repository.

```sh
printf '(prin1 (+ 20 22))\n(terpri)\n' > hello.norn
nornc hello.norn -o hello
./hello
```

The program prints `42`.

### Modules and packages

Run `norn add --help` to see how to add a package. The
[module and package guide](MODULES-DESIGN.md) covers project layout,
imports, and locked offline builds. Install the
[Norn Workers package](https://github.com/lesliesrussell/norn-workers)
for process workers, the
[Norn Formats package](https://github.com/lesliesrussell/norn-formats)
for data codecs, and
[NornPy](https://github.com/lesliesrussell/nornpy) for dense float64 arrays and matrices.

The compiler and runtime in this checkout support NornPy's checked,
zero-copy Accelerate backend. Applications use NornPy's matrix API.
See the [numerical testing report](NUMERICAL-REPORT.md) for measurements,
test coverage, and the worker experiments that led to it.

For record-oriented data such as JSON Lines, use
`(read-line (mut (standard-input)) 1048576)` with a byte limit appropriate
to the application. Use `try` or `handle` for the typed failure. The
result distinguishes EOF from an empty line. The reader strips LF and
preserves other bytes. See the
[raw line input contract](DESIGN.md#bounded-line-input).

## Build from source

On macOS, install the Xcode Command Line Tools, `just`, and Python 3.
From a checkout, run `just` to list recipes, or build the compiler and
compile the smoke example.

```sh
just build
./nornc examples/smoke.norn -o /tmp/smoke
/tmp/smoke
```

### Install from a checkout

Install the compiler and package command into a user-writable prefix.

```sh
just install "$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
nornc --version
norn add --help
```

The installer puts `norn` and `nornc` on the prefix's `bin` path and keeps
the compiler, runtime object, and package tooling together in
`libexec/norn`. The `norn` command uses Python 3 and Git. A second
argument to `just install` specifies a staging root for packaging.
See the [module and package guide](MODULES-DESIGN.md) for project setup
and registry examples.

Run `norn` or `norn help` to list commands. Both `norn` and `nornc`
print the toolchain version with `--version` or `-v`. Homebrew builds
report the installed snapshot version. See the [changelog](CHANGELOG.md)
for release changes.

An output ending in `.o` produces a Mach-O object for separate linking.
Omit `-o` to print LLVM IR. Omit the input filename or use `-` to read
standard input. `NORN_CC` selects the Clang driver, and `NORN_ARCH`
selects arm64 or x86-64. Executable output uses `build/norn-runtime.o`
relative to the compiler by default. The Homebrew formula keeps that layout
inside `libexec`. Set `NORN_RUNTIME` to use a different
runtime object, including one built for a cross-compilation target.

For larger programs with sample inputs, see the [data-processing examples](examples/README.md).

## Install the Codex skill

The [Norn skill](skills/norn/SKILL.md) covers the language and project workflow,
from toolchain setup and modules through offline builds and compiler tests.

Run `just install-skill` from a source checkout that contains the skill.
The command links it into
`${CODEX_HOME:-$HOME/.codex}/skills/norn`. Keep the checkout at its current
location so the link and documentation references continue to work.
In a new Codex session, ask to use `$norn`.

## Common Lisp-style subset

- Signed 64-bit integers, IEEE 754 binary64 floats, immutable byte strings,
  symbols, proper lists, and lexical closures.
  `nil` is the empty list and the only false value. The reader folds
  unescaped names to lowercase and preserves names enclosed in vertical bars.
  A semicolon starts a comment.
- `defun` defines a fixed-arity function. `defvar` initializes a global only
  when it is unbound. `defparameter` always initializes it. Names are resolved
  across the file and top-level forms run in source order.
- Functions and variables have separate namespaces. Use `(f arg ...)` for a
  named call and `(funcall f arg ...)` when `f` evaluates to a function.
  `lambda` makes a closure. `#'name` and `(function name)` obtain a named
  function. The callee and its arguments are evaluated left to right.
- `let*` binds sequentially. An omitted initializer gives `nil`.
  `setq` and `setf` assign existing variable bindings left to right and return
  the last assigned value. `setf` supports variable names as places.
- `progn`, function bodies, and binding bodies evaluate forms in order and
  return the last value. `if` evaluates one branch, and `cond` selects the
  first true clause. A test-only `cond` clause returns its test value.
- `quote` and `'` produce literal data. `list`, `cons`, `car`, and `cdr`
  work on proper lists. A homogeneous quote defaults to a typed list.
  `(car nil)` and `(cdr nil)` return `nil` in a mixed context. Accessing a
  missing element of a typed list raises an error.
- `+`, `-`, `*`, and the numeric comparisons accept integers and floats.
  `(/ 3 2.0)` returns `1.5`. Use `(truncate 3 2)` for the integer
  quotient. `eq` and `eql` compare numbers of the same type and symbols by
  value, and lists and functions by identity.
- String lengths and positions count UTF-8 bytes. `length` also works on
  lists and arrays. Use `string-byte` for byte access and `subseq` for slices.
- `read` reads a form, `end-of-input-p` recognizes end of input, `prin1`
  writes a value, and `terpri` writes a newline. The compiler uses `emit`
  and `emit-c-string` to write output fragments.

## Typed functions

Use Common Lisp's `declaim` and `ftype` to declare a named function's
parameter and return types.

```lisp
(declaim (ftype (function (integer) integer) increment))

(defun increment (x)
  (+ x 1))
```

Typed functions check arguments and return values, including calls through
function values with a declared signature. A function or lambda can also
declare parameter types with `(declare (type integer x))`. Guard a mixed
`sexp` with a predicate such as `integerp` or `consp` before using it as a
scalar or list. Eligible integer, float, and boolean functions use machine words in
their native bodies and box at the boundary with mixed-data code. The
remaining boxed paths and unannotated expressions are part of the unfinished
static-type migration.

Generic declarations can use `(forall (a b) (function (...) ...))` in an
`ftype`. Request a concrete function with `(specialize name (type ...))` in
word-lowered code. See the [specialized map test](tests/specialization.norn)
for one definition instantiated for fixnums, strings, and nested lists.

See the [compiler optimization notes](COMPILER-OPTIMIZATIONS.md) for the typed reduction benchmark and bounds-check audit.

`just bench` runs the original native benchmark suite. The [Stage 3 audit](benchmarks/audit/README.md)
times the same kernels in-process and separates list construction from traversal.
The [representation inventory](benchmarks/audit/representation.md) documents
the word-lowered paths and which paths still use values with runtime tags.

## Shared lists and macros

Lists are immutable and can be shared through bindings, function calls,
closures, and macro expansions. Assignment changes a variable's binding.
`setf` supports variable places. The native runtime uses reference counting for shared values, and the
compiler checks ownership for resources such as arrays and files.

`defmacro` receives unevaluated forms. Its body runs at compile time and can
call Norn functions, destructure parameters, and collect forms with `&rest`
or `&body`. Backquote builds a template, comma evaluates an expression inside
it, and comma-at splices a list. Use `gensym` for temporary names and
`macroexpand` to inspect an expansion. Pass the offending syntax and a
message to `macro-error` for a source-located diagnostic.

```lisp
(defmacro repeat-twice (&body body)
  `(progn ,@body ,@body))
```

The [core macro library](core-macros.norn) defines `when`, `unless`, `cond`,
`and`, `or`, and `let` in Norn. It also defines `loop while … do …` and `dotimes`. The [pattern matcher](examples/pattern-matcher.norn)
and [query language](examples/query.norn) use the same macro facilities as
ordinary programs.

### Stage 1 test changes

- Replaced `tests/ownership.norn` with shared-list cases covering bindings,
  globals, closures, reassignment, and identity. Added a rejection for
  `setf` on `car`.
- Removed the move-only rejection cases for an explicit move, repeated
  implicit use, a conditional move, moving a global, an untyped parameter,
  a helper that returns a list, a list-or-integer join, moving a loan, and
  the injected list move in a copy of the compiler source.
- Kept the mixed-input test and changed its expected list result to two
  shared uses. Kept the integer and symbol tests and the unrelated
  type, arity, overflow, and bootstrap checks.

## Tail calls

Compiled functions transfer control directly from tail positions, including
the last form in a body and the selected branch of an `if`. Calls through
function values and calls with a different arity also discard the outgoing
machine frame. The tests run 100 million self-recursive and 100 million
mutually recursive calls with a 256 KiB stack.

Constant stack space does not bound the size of data that a loop keeps live.

## Bootstrap

The private C seed builds an initial LLVM emitter from `bootstrap.norn`.
That emitter runs the ownership analysis and writes LLVM IR for the first
native compiler. Stage 1 compiles the same source through LLVM at `-O3`
for stage 2. The installed `nornc` is stage 2.

```sh
just build-stage2
./build/norn-stage2 bootstrap.norn -o /tmp/norn-stage3.o
cmp build/norn-stage2.o /tmp/norn-stage3.o
cc -Wl,-dead_strip /tmp/norn-stage3.o build/norn-driver.o -o /tmp/norn-stage3
```

`just check` verifies the byte-for-byte object fixed point and tests native
arm64 and x86-64 objects, mixed-data checks, callback signatures, and
constant-stack tail calls.
