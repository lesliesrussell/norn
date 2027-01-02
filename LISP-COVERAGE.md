# Norn and Common Lisp coverage

Norn 0.3.0. The inventory uses the checked-in source and test fixtures. The examples were reviewed statically. Examples show the syntax of individual forms. A name such as `step`, `stream`, or `p` stands for a suitably declared function or bound value. File examples that open a resource assume the file exists where required.

**Present** means the operation works in the stated domain. **Partly working** means Norn has the same name or a direct counterpart with a narrower or different contract. **Missing** means source and tests provide no implementation. **Left out on purpose** means the current design explicitly rejects the feature or uses a different model. This inventory covers the language, bundled core, and compiler-recognized hooks. Example-defined functions and compiler implementation helpers are not built-ins.

Norn sources of record include [compiler forms, signatures and lowering](bootstrap.norn), [reader and primitive registry](norn_runtime.h), [native runtime](native_runtime.c), [core macros](core-macros.norn), [macro evaluator](macro_runtime.h), and the [design notes](DESIGN.md). Common Lisp names and contracts are compared against the [HyperSpec symbol index](https://www.lispworks.com/documentation/HyperSpec/Front/X_AllSym.htm) and [evaluation model](https://www.lispworks.com/documentation/HyperSpec/Body/03_ab.htm).

## Core forms and syntax

| Form or syntax | One-line Norn example | Coverage and Common Lisp difference |
|---|---|---|
| `quote`, apostrophe | `'(a 2)` | Present for Norn data. The expected type determines a list constant's representation. Without one, homogeneous supported elements give a typed list and other data uses a mixed list. Macro quotes remain mixed syntax. Dotted and circular literals are unsupported. |
| `if` | `(if (null xs) 0 1)` | Present, including omitted else yielding `nil`. Only `nil` is false. |
| `progn` | `(progn (prin1 1) 2)` | Present for sequencing and a single result. The expander also flattens top-level `progn`. |
| `let*` | `(let* ((x 1) (y (+ x 1))) y)` | Partly working as Common Lisp. Sequential lexical bindings and omitted initializers are supported. No special binding and owned initializers may transfer ownership. |
| `setq` | `(let* ((x 1)) (setq x 2))` | Partly working. Assigns existing lexical or global bindings left to right. No symbol-macro places, implicit creation of an undeclared global, or assignment of owned resources. Mutable captures are checked for cycles. |
| `setf` | `(setf (aref a 0) 9)` | Partly working. Variable places and owned-array `aref` stores are supported. Generalized places and `setf` expanders are absent. Variable example: `(let* ((x 0)) (setf x 9))`. |
| `lambda` | `(lambda (x) (+ x 1))` | Partly working. Lexical closures and leading parameter type declarations work. Native parameter lists are fixed or end in `&rest`. Mutable shared captures and resource captures are restricted. A lambda may also occur directly in operator position, as in `((lambda (x) x) 1)`. |
| `function`, sharp-quote | `#'step` or `(function (lambda (x) x))` | Partly working. Resolves a statically known callable or builds a closure. The native compiler checks concrete signatures when calling across typed or mixed boundaries. General Common Lisp function names such as `(setf name)` are absent. |
| `defun` | `(defun step (x) (+ x 1))` | Partly working. Top-level functions are indexed across the file, have native arity and ownership checks, and support fixed parameters or a final rest list. No general Common Lisp lambda lists, implicit named `block`, or general runtime definition installation. |
| `defvar` | `(defvar *count* 0)` | Partly working. Declares a global and initializes it only if unbound. Initializer may be omitted. Does not proclaim the name special or create dynamic bindings. |
| `defparameter` | `(defparameter *limit* 100)` | Partly working. Sets a global when the definition executes. Does not proclaim it special. |
| `declaim` | `(declaim (ftype (function (fixnum) fixnum) step))` | Partly working. The compiler accepts `ftype`, global `type`, and its internal aggregate declarations. No general proclamation facility. |
| `declare` | `(lambda (x) (declare (type fixnum x)) (+ x 1))` | Partly working. Leading local `type` declarations describe parameters or bindings. The compiler checks consistency. General declarations such as `special`, `inline`, `ignore` and `optimize` are absent. |
| `ftype` declaration | `(declaim (ftype (function (&rest fixnum) fixnum) sum))` | Partly working. A checked native contract describing parameters, one result, and optional `:fails`. Names must resolve to source definitions. |
| `type` declaration | `(declaim (type fixnum *count*))` | Partly working. Known globals or local bindings may be annotated with a Norn type. This is not the full Common Lisp type-specifier algebra. |
| `the` | `(the (list-of fixnum) nil)` | Partly working. Checked by the compiler against its value and representation rules. It supplies context, not a general dynamic coercion. |
| `defmacro` | ``(defmacro twice (x) `(+ ,x ,x))`` | Partly working. Top-level source macros run in Norn's compile-time evaluator, with destructuring and final `&rest` or `&body`. No `&whole`, `&environment`, optional or keyword macro parameters, or general lexical macro environment. |
| Backquote, `quasiquote` | `(let* ((x 3)) (quasiquote (a (unquote x))))` | Partly working as a reader feature. Norn has named expansion forms and proper-list templates, including nesting. Common Lisp specifies backquote notation without requiring these underlying operator names. |
| Comma, `unquote` | ``(let* ((x 3)) `(a ,x))`` | Present inside a template. Named form `(unquote x)` is Norn syntax. Outside a template it is rejected. |
| Comma-at, `unquote-splicing` | ``(let* ((xs '(2 3))) `(1 ,@xs))`` | Partly working. Splices proper lists. No Common Lisp comma-dot syntax. |
| `&rest` | `(defun all (&rest xs) xs)` | Partly working. One final parameter. A typed function signature supplies a rest element type. A heterogeneous rest list uses mixed data. |
| `&body` | ``(defmacro seq (&body forms) `(progn ,@forms))`` | Present for the macro evaluator's final body parameter. Not a native function parameter marker. |
| `nil` and `t` | `(if nil 0 t)` | Present. `nil` is false and the empty list. `t` is true and a symbol. No general constant declaration facility. |
| Ordinary application | `(step 4)` | Present. Function and variable namespaces are separate and arguments evaluate left to right. Native tail calls can discard the outgoing frame. |

Evidence: [common-lisp fixture](tests/common-lisp.norn), [rest parameters](tests/rest-parameters.norn), [macro and rejection checks](tests/check.sh), [C bootstrap closures](tests/bootstrap-bindings.norn), [type/effect rejections](tests/effect-rejections.sh), [tail calls](tests/tail-calls.norn).

## Bundled macros

| Macro | One-line Norn example | Coverage and Common Lisp difference |
|---|---|---|
| `when` | `(when t 3)` | Present for single-result conditional bodies. |
| `unless` | `(unless nil 3)` | Present for single-result conditional bodies. |
| `cond` | `(cond ((null xs) 0) (t 1))` | Present. A test-only clause returns its already evaluated test value. |
| `and` | `(and t 4)` | Present for short-circuit single values, with no operands yielding `t`. |
| `or` | `(or nil 4)` | Present for short-circuit single values, with no operands yielding `nil`. |
| `let` | `(let ((x 1) (y 2)) (+ x y))` | Partly working. Initializers run left to right in the enclosing scope, and each binding keeps its inferred type. No dynamic binding. |
| `loop` | `(let* ((i 0)) (loop while (< i 3) do (setq i (+ i 1))))` | Partly working. Only `while TEST do BODY`. No clauses such as `for`, `collect`, `finally`, or implicit block for `return`. |
| `dotimes` | `(dotimes (i 3) (prin1 i))` | Partly working. Integer counter with optional result, lowered to a local jump. No Common Lisp implicit nonlocal exit or tagbody semantics. |
| `dolist` | `(dolist (x '(1 2)) (prin1 x))` | Partly working. Traverses a proper list, preserves the element type of a typed list, and evaluates the optional result with the variable bound to `nil`. No implicit block or tagbody. |
| `labels` | `(labels ((down (n) (if (= n 0) 0 (down (- n 1))))) (down 3))` | Partly working. Exactly one fixed-arity local function, entered and recursively called directly in tail position. No mutual local recursion, escaping local function values, or general non-tail uses. |
| `defstruct` | `(defstruct point (x fixnum) (y fixnum))` | Partly working. Nominal immutable records with typed fields, a positional constructor, predicate, readers, and keyword replacements on copy. Common Lisp normally uses keyword construction and writable slots. Its slot defaults, inheritance and options are absent. |
| `defunion` | `(defunion shape (circle (r fixnum)) (square (side fixnum)))` | Present, Norn extension. Closed immutable nominal sum type, optionally parameterized. No ANSI Common Lisp counterpart. |
| `match` | `(match (to-sexp '(1)) ((list (var x)) x) (_ nil))` | Present, Norn extension. Literal, variable, wildcard, list, cons, and typed record/case patterns. Optional `:when` guards and checked aggregate coverage. |
| `handle` | `(handle (positive -5) ((negative (var n)) (- 0 n)))` | Present, Norn extension. Handles declared error values by pattern, with matching success/handler types. Does not install a Common Lisp condition handler. |
| `incf` | `(let* ((x 1)) (incf x))` | Partly working. Variable or named-array element place, optional delta, and the new value. No general place expanders. |
| `decf` | `(let* ((x 3)) (decf x 2))` | Partly working. Same place restrictions as `incf`. |
| `push` | `(let* ((xs '(2))) (push 1 xs))` | Partly working. Evaluates the item before the place index, stores the new list and returns it. Norn places and immutable proper-list rules apply. |
| `pop` | `(let* ((xs '(1 2))) (pop xs))` | Partly working. Updates a supported place and returns its first value, or `nil` when empty. The result is mixed data to allow either an element or `nil`. |
| `prog1` | `(prog1 1 (prin1 2))` | Present for ordinary storable values. Owned resources follow lexical restrictions. |
| `case` | `(case 2 ((1 2) 'small) (otherwise 'other))` | Partly working. Evaluates the key once, uses `eql`, and allows a final `t` or `otherwise`. With no default, it returns mixed data so an unmatched key can yield `nil`. |
| `compiler-bootstrap` | `(compiler-bootstrap (to-sexp 1) 1)` | Present, compiler hook. Expands to the native arm or the C-seed arm according to `native-source-p`. |

Evidence: [core definitions](core-macros.norn), [local jump tests](tests/jump-loops.norn), [aggregate tests](tests/aggregates.norn), [effect tests](tests/effects.norn).

## Built-in functions and operators

Some entries are recognized directly by the compiler. A supported direct call does not imply the name can always be taken as a first-class function with `#'`.

| Name | One-line Norn example | Coverage and Common Lisp difference |
|---|---|---|
| `+` | `(+ 2 0.5)` | Partly working. Any number of integers or floats. Zero arguments yield zero. Integer-only calls check intermediate overflow. |
| `-` | `(- 0.5)` | Partly working. One or more integers or floats. Unary subtraction negates and longer chains fold left. Integer-only calls check overflow. |
| `*` | `(* 2 0.5)` | Partly working. Any number of integers or floats. Zero arguments yield one. Integer-only calls check intermediate overflow. |
| `/` | `(/ -7 2.0)` | Partly working. Binary IEEE division requires at least one float. Two integers are a compile error. Use `truncate` for an integer quotient. |
| `truncate` | `(truncate -7 2)` | Partly working. Returns the signed 64-bit quotient toward zero, with an optional divisor and no secondary remainder. Nonfinite or out-of-range results are errors. |
| `floor` | `(floor -3.1)` | Partly working. Returns the signed 64-bit quotient rounded down, with an optional divisor and no remainder value. |
| `ceiling` | `(ceiling -3.1)` | Partly working. Returns the signed 64-bit quotient rounded up, with an optional divisor and no remainder value. |
| `round` | `(round 2.5)` | Partly working. Returns the signed 64-bit quotient rounded to nearest, halfway to even, with an optional divisor and no remainder value. |
| `float` | `(float 3)` | Partly working. Converts an integer to binary64 or returns its float operand. No prototype argument. |
| `sqrt` | `(sqrt 9)` | Partly working. Computes a binary64 square root, including IEEE NaN outside the real domain. |
| `expt` | `(expt 2 3)` | Partly working. Computes a binary64 power for integer or float operands. |
| `exp` | `(exp 1)` | Partly working. Computes the binary64 natural exponential. |
| `log` | `(log 2)` | Partly working. Computes the binary64 natural logarithm. The optional CL base is absent. |
| `sin` | `(sin 0.5)` | Partly working. Computes binary64 sine in radians. |
| `cos` | `(cos 0.5)` | Partly working. Computes binary64 cosine in radians. |
| `tan` | `(tan 0.5)` | Partly working. Computes binary64 tangent in radians. |
| `atan` | `(atan 1.0 1.0)` | Partly working. Computes a binary64 arctangent in radians, with optional second operand in CL argument order. |
| `<` | `(< 1 1.5 2)` | Partly working. One or more integers or floats, with adjacent strict comparisons. |
| `=` | `(= 2 2.0)` | Partly working. One or more integers or floats. All must compare equal. |
| `>` | `(> 3 2.5 1)` | Partly working. One or more integers or floats, with adjacent strict comparisons. |
| `>=` | `(>= 3 3.0 2)` | Partly working. One or more integers or floats, with adjacent greater-or-equal comparisons. |
| `<=` | `(<= 1 1.0 2)` | Partly working. One or more integers or floats, with adjacent less-or-equal comparisons. |
| `/=` | `(/= 1 2.5 3)` | Partly working. One or more integers or floats, comparing all pairs for distinctness. |
| `not` | `(not nil)` | Present, direct calls expand to `null`. |
| `1+` | `(1+ 4)` | Partly working. Inlined checked integer or IEEE float increment. |
| `1-` | `(1- 4)` | Partly working. Inlined checked integer or IEEE float decrement. |
| `min` | `(min 3 1 2)` | Partly working. One or more integers or floats, with NaN propagation. |
| `max` | `(max 3 1 2)` | Partly working. One or more integers or floats, with NaN propagation. |
| `abs` | `(abs -7.5)` | Partly working. Works on integers and floats. The absolute value of the minimum fixnum overflows. |
| `zerop` | `(zerop 0)` | Partly working. Accepts integers and floats. |
| `plusp` | `(plusp 2)` | Partly working. Accepts integers and floats. |
| `minusp` | `(minusp -2)` | Partly working. Accepts integers and floats. |
| `evenp` | `(evenp -4)` | Present for Norn integers. |
| `oddp` | `(oddp -3)` | Present for Norn integers. |
| `mod` | `(mod -7 3)` | Partly working. Fixnum remainder with the divisor's sign, giving 2 here. |
| `rem` | `(rem -7 3)` | Partly working. Fixnum remainder with the dividend's sign, giving -1 here. |
| `eq` | `(eq 42 42)` | Partly working. Alias of Norn `eql`. Numbers of the same type compare by value and symbols by spelling, with identity for reference objects. |
| `eql` | `(eql 'name 'name)` | Partly working. Same-kind numeric value or symbol spelling. Float NaNs compare unequal and signed zeros compare equal. Reference objects compare by identity. |
| `equal` | `(equal '(1 "x") '(1 "x"))` | Partly working. Recurses through list contents and compares string content. Other supported objects use Norn `eql` behavior. No Common Lisp pathname or bit-vector cases. |
| `cons` | `(cons 1 '(2 3))` | Partly working. The tail must be a proper list or `nil`. Cells are immutable. |
| `car` | `(car '(1 2))` | Present for proper lists and `nil`. No dotted-cell input. Typed lists may return an unboxed element. |
| `cdr` | `(cdr '(1 2))` | Present for proper lists and `nil`. The result can share the original tail. No arbitrary dotted result. |
| `list` | `(list 1 'two "three")` | Present for zero or more values in Norn's storable domain. Native calls may specialize homogeneous lists. Uniquely owned resources cannot be elements. |
| `append` | `(append '(1) '(2 3))` | Partly working. Zero or more proper lists. Copies all prefixes and shares the final list. Two-argument calls also work in bodies with an undeclared result type. A dotted final object is intentionally unsupported. |
| `first` | `(first '(1 2))` | Present for proper lists or `nil`. |
| `second` | `(second '(1 2))` | Present for proper lists or `nil`. |
| `third` | `(third '(1 2 3))` | Present for proper lists or `nil`. |
| `rest` | `(rest '(1 2))` | Present for proper lists or `nil`. Shares the tail. |
| `nth` | `(nth 1 '(a b))` | Partly working for nonnegative fixnum indices. An out-of-range mixed access returns `nil`. A typed access reports an empty typed list. |
| `nthcdr` | `(nthcdr 1 '(a b))` | Present for nonnegative fixnum indices. Shares the suffix. |
| `last` | `(last '(a b c) 2)` | Present for proper lists and an optional nonnegative fixnum count, default one. |
| `reverse` | `(reverse '(a b c))` | Partly working. Returns a fresh reversed list. Arrays and strings are outside its domain. |
| `mapcar` | `(mapcar #'1+ '(1 2 3))` | Present on proper lists, including several lists and short-input termination. See callback signatures below. |
| `mapc` | `(mapc #'1+ '(1 2 3))` | Present on proper lists, including several lists. Returns the original first list. |
| `reduce` | `(reduce #'+ '(1 2 3) :initial-value 10)` | Partly working. Left fold on a list, optional `:initial-value`, and empty `#'+` and `#'*` identities. Homogeneous fixnum and float folds using built-in addition or multiplication can use a specialized loop. Exposed as a direct-call macro. An arbitrary binary callback on an empty list requires an initial value. No `:from-end`, `:key`, or range keywords. |
| `find` | `(find 'b '(a b c))` | Partly working. The default forward list search uses `eql`, with absent items yielding `nil`. CL sequence and keyword options are absent. |
| `position` | `(position 'b '(a b c))` | Partly working. Returns the zero-based fixnum index of the first `eql` match or `nil`. List only, with no keyword options. |
| `member` | `(member 'b '(a b c))` | Partly working. Returns the original suffix at the first `eql` match. No test or key keywords. |
| `assoc` | `(assoc 'b '((a 1) (b 2)))` | Partly working. Returns the matching entry itself. Entries are proper lists. Dotted pairs and keyword options are absent. |
| `remove` | `(remove 'a '(a b a))` | Partly working. Removes all default `eql` matches from a list and preserves order. No keyword options. |
| `remove-if` | `(remove-if #'oddp '(1 2 3 4))` | Partly working. Removes all predicate matches from a list. No keyword options. |
| `remove-if-not` | `(remove-if-not #'oddp '(1 2 3 4))` | Partly working. Keeps all predicate matches in order. No keyword options. |
| `remove-duplicates` | `(remove-duplicates '(a b a))` | Partly working. Keeps the last `eql` occurrence, as Common Lisp does by default. Quadratic worst case. No keyword options. |
| `every` | `(every #'oddp '(1 3))` | Present for one or several proper lists and stops at the shortest. Empty input returns `t`. |
| `some` | `(some #'oddp '(2 3))` | Present for one or several proper lists. Returns the first non-`nil` predicate result, or `nil`. |
| `count-if` | `(count-if #'evenp '(1 2 4))` | Partly working. Counts matches in a proper list. No keyword options. |
| `sort` | `(sort '(3 1 2) #'<)` | Partly working, with a deliberate difference. Stable merge sort returns a new list and leaves the original spine intact. Common Lisp `sort` can mutate and is not required to be stable. No sequence or `:key` options. With `#'<`, signed zeros tie and NaNs are unordered. |
| `null` | `(null nil)` | Present. Tests `nil`. |
| `consp` | `(consp '(1))` | Present for nonempty lists, including typed lists. Norn has no independently constructible dotted cons. |
| `symbolp` | `(symbolp nil)` | Present within Norn's symbol domain, including `nil`. |
| `integerp` | `(integerp -3)` | Present within Norn's signed 64-bit integer domain. |
| `floatp` | `(floatp 3.0)` | Present for Norn binary64 values. |
| `stringp` | `(stringp "norn")` | Present for Norn strings. |
| `string=` | `(string= "Norn" "norn")` | Partly working. Two actual strings, whole-string byte comparison, case-sensitive. No CL string designators or range keywords. |
| `string-byte` | `(string-byte "é" 0)` | Present, Norn extension. Returns the unsigned byte at a zero-based position. Out-of-range positions are fatal. |
| `subseq` | `(subseq "abc" 1 3)` | Partly working. String only. Returns a fresh string from a half-open byte range, with optional end. Common Lisp uses sequence element indices. |
| `join-strings` | `(join-strings '("a" "b"))` | Present, Norn extension. Joins a typed list of strings in one allocation, without a separator. |
| `integer-to-string` | `(integer-to-string -42)` | Present, Norn extension. Returns the signed decimal spelling of a fixnum. |
| `parse-integer` | `(try (parse-integer "-42"))` | Partly working. Requires one complete signed decimal fixnum with no whitespace or trailing bytes. Returns a typed failure, with no secondary position value or CL keyword arguments. |
| `float-to-string` | `(float-to-string -0.0)` | Present, Norn extension. Uses the shortest round-trip float spelling, preserving the sign of zero. NaN payloads are outside the text contract. |
| `parse-float` | `(try (parse-float "2.5e-3"))` | Present, Norn extension. Requires one complete float token and returns a typed failure for invalid text. |
| `funcall` | `(funcall #'step 7)` | Partly working. The callee is a function value with a statically determined signature or an explicit checked conversion from mixed data. No arbitrary runtime symbol designator. |
| `apply` | `(apply #'sum-rest 0 (checked-list (list-of fixnum) '(1 2)))` | Partly working. Requires an exact signature with a declared rest parameter. The final list supplies compatible rest elements. Fixed arguments must be explicit. No general application to fixed-arity functions using elements of the final list. |
| `read`, form mode | `(read)` | Partly working. Reads one form from stdin. Returns a distinguished EOF value. No stream, EOF-option, recursive-p or readtable arguments. |
| `end-of-input-p` | `(end-of-input-p (read))` | Present, Norn extension. Distinguishes EOF from the data value `nil`. |
| `prin1` | `(prin1 '(1 "x"))` | Partly working. Prints one value to stdout and returns it. No stream designator or dynamic print controls. |
| `terpri` | `(terpri)` | Partly working. Writes a newline to stdout and returns `nil`. No stream argument. |
| `error` | `(error 'invalid-input)` | Partly working. Fatal, with a quoted symbol message. No condition designator, format arguments, handler stack, or restart protocol. |
| `gensym` | `(gensym)` | Partly working. No arguments. Compiler/runtime use generated names in an internal namespace. No prefix, numeric argument, or `*gensym-counter*` interface. |
| `macroexpand` | `(macroexpand '(when t 1))` | Partly working. Repeated outer expansion in the active or installed macro context. No environment argument or secondary changed-p result. |
| `make-array` | `(make-array 3 :element-type 'float)` | Partly working. One-dimensional fixed-size owned array with required literal element type. Fixnums and floats have zero defaults. No multidimensional, displaced, adjustable, fill-pointer, or `:initial-contents` options. |
| `aref` | `(aref a 0)` | Partly working. One bounds-checked index into an owned/borrowed Norn array. No rank-polymorphic indexing or string access. |
| `length` | `(length a)` | Partly working. Counts elements in proper lists, returns array length, or reads a string’s stored byte length. |
| `open` | `(try (open "out.txt" :write))` | Partly working. String path, default read or literal `:write`/`:append`, unique file owner, typed `io-error`. No Common Lisp pathname/stream designators, keyword option list or binary modes. |
| `read`, file mode | `(try (read (mut stream)))` | Partly working. Reads remaining text, not one Lisp object. EOF yields an empty string. Embedded zero bytes are preserved. |
| `write` | `(try (write (mut (standard-output)) "hello"))` | Partly working. File first, string second, writes text and returns bytes written. Common Lisp writes an object and accepts printer keywords. |
| `close` | `(try (close (move stream)))` | Partly working. Consumes the owner and can return a typed I/O failure. No `:abort` or closing a borrowed stream. |
| `standard-input` | `(try (read-fixnum (mut (standard-input))))` | Present, Norn extension. Process-owned endpoint usable directly in a `mut` file operation. Common Lisp exposes `*standard-input*` as a special variable. |
| `standard-output` | `(try (write (mut (standard-output)) "ok"))` | Present, Norn extension. Process-owned endpoint, not a first-class stream owner or dynamically bound CL variable. |
| `command-line-arguments` | `(command-line-arguments)` | Present, Norn extension. Typed list of strings excluding the executable name. ANSI Common Lisp has no portable equivalent. |
| `read-line` | `(try (read-line (mut stream) 4096))` | Partly working. Reads up to a required byte limit and returns `(option string)` or `data-error`. Strips LF while preserving other bytes. Common Lisp uses optional EOF controls and a secondary return value. |
| `read-fixnum` | `(try (read-fixnum (mut stream)))` | Present, Norn extension. Streaming decimal signed 64-bit token or `data-error`. |
| `read-float` | `(try (read-float (mut stream)))` | Present, Norn extension. Reads one float token or returns `data-error`. |
| `read-string` | `(try (read-string (mut stream)))` | Present, Norn extension. Streaming quoted string with reader escapes or `data-error`. |
| `enter-list` | `(try (enter-list (mut stream)))` | Present, Norn extension. Consumes an opening delimiter and increments reader nesting. |
| `leave-list` | `(try (leave-list (mut stream)))` | Present, Norn extension. Consumes a closing delimiter for the current list. |
| `data-end-p` | `(try (data-end-p (mut stream)))` | Present, Norn extension. Skips whitespace/comments and tests top-level EOF. EOF within a list is an error. |
| `fail` | `(fail (make-io-failure 'open 2))` | Present, Norn form. Produces a declared error return from a failing function. |
| `try` | `(try (open "input.txt"))` | Present, Norn form. Extracts the success result or propagates a declared error. An unhandled top-level failure exits. |
| `borrow` | `(car (borrow xs))` | Present, Norn ownership marker for a supported non-resource binding. Owned arrays and files use resource borrowing rules instead. |
| `move` | `(take-first (move a))` | Present, Norn ownership marker. Transfers an owned argument when required. Existing non-resource modes are compiler-checked. |
| `mut` | `(update-first (mut a))` | Present, Norn ownership marker for exclusive resource borrows. Also appears in formal parameters and types. |
| `to-sexp` | `(to-sexp 7)` | Present, Norn form. Explicitly boxes/widens supported values to mixed data. Owned resources cannot become shared S-expressions. |
| `sexp-list-view` | `(sexp-list-view '(1 2))` | Present, Norn operator. Checks or views mixed input as a proper list and can reuse its spine. |
| `checked-list` | `(checked-list (list-of fixnum) '(1 2))` | Present, Norn form. Checks and copies mixed/typed input into the concrete typed representation. Reports invalid element paths. |
| `checked-record` | `(checked-record point p-as-sexp)` | Present, Norn form. Checks a mixed value against a concrete nominal record signature. |
| `function-to-sexp` | `(function-to-sexp #'step)` | Present, Norn form. Packs a concretely typed callable into mixed data. |
| `sexp-to-function` | `(sexp-to-function (function (fixnum) fixnum) boxed-step)` | Present, Norn form. Checks the exact boxed call signature, including errors and ownership modes. |
| `specialize` | `(specialize map-words (fixnum fixnum))` | Present, Norn form. Instantiates a `forall` declaration with concrete types at compile time. |
| `clone` | `(clone '(a (b)))` | Present, Norn primitive. Copies mixed pair trees. Other values can be returned unchanged. No universal deep-copy contract. |

List operations specialize for concrete element types and continue to accept mixed lists. Suffixes, filters, concatenation of lists with a common element type, and sorting preserve that type. `mapcar` uses the callback result type when it can store it in a typed list. Callbacks may declare concrete parameters, and ordinary lambdas can infer their parameter types from the inputs. Direct references to primitive operators get adapters where needed. Operations such as `find`, `position`, and `some` use mixed results when they can return either a value or `nil`. When a typed accessor promises an element, accessing an absent element reports an empty typed list. Mixed accessors retain the `nil` result.

Direct arithmetic and comparison calls evaluate every operand once, left to right, before combining values. Two-operand integer arithmetic and comparisons retain their checked lowering, apart from `/`. Mixed numeric calls promote integers to binary64. Numeric equality and ordered comparisons involving NaN return false. `/=` treats NaN as unequal to every value.

Evidence: [generic lists and contextual literals](tests/generic-lists.norn), [randomized and million-element list fixtures](tests/everyday-lists.py), [list algorithms](core-library.norn), [operator tests](tests/operators.norn), [native signatures](bootstrap.norn), [primitive definitions](norn_runtime.h), [ownership and arrays](tests/owned-arrays.norn), [rest calls](tests/rest-parameters.norn), [shared tails](tests/shared-list-random.norn), [typed-reader tests](tests/typed-reader.py), [specialization](tests/specialization.norn).

## Types and generated operations

| Type or type constructor | One-line Norn example | Coverage and Common Lisp difference |
|---|---|---|
| `integer` | `(the integer -7)` | Partly working. Signed 64-bit only. No bignums or parameterized integer intervals. |
| `fixnum` | `(the fixnum 9223372036854775807)` | Partly working. Alias of `integer` in annotations. Unlike Common Lisp it does not select a proper subset of the language's integers. Boxing is an implementation detail. |
| `float` | `(the float -0.5)` | Partly working. One IEEE 754 binary64 type, stored in a machine word in typed code and a counted box in mixed data. |
| `boolean` | `(the boolean t)` | Present for `nil`/`t`, with a native word representation. |
| `symbol` | `(the symbol 'name)` | Partly working. Names without packages or symbol property lists, with byte spelling and reader case rules. |
| `string` | `(the string "norn")` | Partly working. Immutable length-prefixed byte text, including zero bytes. Indices and lengths count UTF-8 bytes. No separate character type or mutable character array. |
| `list` | `(the list (sexp-list-view '(1 "two")))` | Partly working. Empty or proper immutable shared list. No dotted/cyclic cons structures. |
| `(list-of T)` | `(the (list-of fixnum) nil)` | Present, Norn constructor. Concrete elements are integers, floats, booleans, symbols, strings, or recursively supported typed lists. `(list-of sexp)` normalizes to `list`. |
| `sexp` | `(the sexp (to-sexp 7))` | Present, Norn mixed-value type. Supports the runtime's tagged data and explicitly boxed concrete functions and records. No owned file or array. |
| `function` | `(declaim (type function *callback*))` | Partly working. The bare annotation is recognized, but exact signatures govern typed invocation. It is not a dynamic CL function-designator interface. |
| `(function (...) result)` | `(the (function (fixnum) fixnum) #'step)` | Partly working. Exact parameter/result contract with optional final rest element type and `:fails ErrorUnion`. No CL multiple-value or full lambda-list type specifiers. |
| `(forall (...) ...)` | `(declaim (ftype (forall (a) (function (a) a)) identity-word))` | Present, Norn generic declaration syntax. Specializes at compile time. Not a runtime value type. |
| `(array-of T)` | `(declaim (ftype (function ((array-of fixnum)) fixnum) first-item))` | Present, Norn type. Unique owner of a contiguous mutable array. Elements can be supported word-list/scalar types, mixed values, general proper lists, or supported concrete function types. Arrays/files are not elements. |
| `file` | `(declaim (ftype (function (file) fixnum) inspect-file))` | Present, Norn type. Owned text-file resource. Borrowed by default as a parameter. |
| `(mut Resource)` | `(declaim (ftype (function ((mut file)) fixnum) inspect-mutable))` | Present, Norn resource parameter type. Exclusive borrow for a file or supported array. |
| `(move Resource)` | `(declaim (ftype (function ((move (array-of fixnum))) fixnum) consume-array))` | Present, Norn resource parameter type. Transfers ownership. |
| User nominal struct | `(let* ((p (make-point 1 2))) (point-x p))` | Partly working relative to CL structures. Norn fields are immutable and statically represented. No general slot-setting protocol. |
| User nominal union | `(shape-p (make-circle 2))` | Present, Norn type. A closed sum with separately named case constructors and readers. |
| Parameterized record/union | `(the (option fixnum) (make-some 2))` | Present, Norn type. Concrete type arguments can be inferred or specified. Exact instantiations are distinguished. |
| `(option T)` | `(the (option fixnum) (make-none (fixnum)))` | Present, built-in union with `none` and `some`. Not a Common Lisp standard type. |
| `io-error` | `(the io-error (make-io-failure 'open 2))` | Present, built-in union containing `io-failure` with operation and numeric code. CL uses conditions such as `file-error`, not this return type. |
| `parse-integer-error` | `(make-invalid-integer "1.5")` | Present, built-in union with `invalid-integer` and `integer-out-of-range` cases carrying the original input string. |
| `parse-float-error` | `(make-invalid-float "1/2")` | Present, built-in union. The `invalid-float` case carries the original text. |
| `data-error` | `(the data-error (make-data-failure "<stdin>" 1 'expected-fixnum))` | Present, built-in union containing `data-failure` with file, line, and reason. |

Each declaration generates a type predicate, for example `(point-p p)`. A struct also generates a positional constructor `(make-point 1 2)`, a reader per field `(point-y p)`, and a named-field copy `(copy-point p :y 9)`. Each union case gets its constructor and field readers, for example `(make-circle 2)` and `(circle-r c)` for a `shape` value. Built-in generated names follow the same rule:

| Union | Generated functions and examples |
|---|---|
| `option` | `(option-p (the (option fixnum) (make-some 1)))`, `(make-some 1)`, `(make-none (fixnum))`, `(some-value opt)` |
| `io-error` | `(io-error-p e)`, `(make-io-failure 'open 2)`, `(io-failure-operation e)`, `(io-failure-code e)` |
| `data-error` | `(data-error-p e)`, `(make-data-failure "<stdin>" 1 'expected-fixnum)`, `(data-failure-file e)`, `(data-failure-line e)`, `(data-failure-reason e)` |

Internal classifications are not legal standalone user annotations. Examples of their producers are `nil` for `nil-value`, `t` for `true-value`, `(error 'stop)` for `bottom`, `(read)` at EOF for the runtime EOF tag, and `(sexp-list-view x)` for a `list-value` view. The compiler also tracks inferred/unknown values, lexical ownership and loans, and uninitialized slots, such as `(defvar *pending*)` before initialization. These are compiler/runtime states, not additional user-definable types.

Evidence: [type validator and aggregate generation](bootstrap.norn), [aggregate fixtures](tests/aggregates.norn), [ownership rejections](tests/array-rejections.sh), [boxed integers](tests/integer-boxes.norn), [representation notes](DESIGN.md).

## Compiler and macro-runtime hooks

These names are present for the roles shown. They have no ANSI Common Lisp counterpart under the same name and are not a promise of a stable application API.

| Name | One-line Norn example | Role |
|---|---|---|
| `emit` | `(emit 'hello)` | Write a symbol's spelling without printer formatting. |
| `emit-c-string` | `(emit-c-string "hello")` | Write a C string literal for a source string or symbol. |
| `emit-c-integer` | `(emit-c-integer 7)` | C seed/macro primitive for emitting a C integer literal. Not in the native user-call table. |
| `emit-llvm-string` | `(emit-llvm-string "a")` | Write the LLVM byte-array literal with its terminator. |
| `emit-ir-fragments` | `(emit-ir-fragments '(word 7))` | Write IR fragments consisting of symbols and integers. |
| `join-names` | `(join-names 'hello 'world)` | Intern concatenated symbol spellings. No general string concatenation. |
| `%syntax-append` | `(%syntax-append '(a) '(b))` | Binary proper-list primitive retained for compiler syntax manipulation. |
| `%list-length` | `(%list-length (to-sexp '(a b)))` | On-demand list branch of the public `length` operation. |
| `source-path` | `(source-path)` | Return the current source filename string. |
| `source-form-line` | `(source-form-line form)` | Return a syntax object's source line or compiler fallback. |
| `source-context` | `(source-context form)` | Set the compiler's diagnostic location and definition name from a form. |
| `syntax-origin` | `(syntax-origin original generated)` | Copy source location onto an expanded form. |
| `native-source-p` | `(native-source-p)` | Seed/macro primitive used by `compiler-bootstrap`, not a normal native user-call entry. |
| `%program-tree` | `(%program-tree (to-sexp forms))` | Convert source forms into the compiler's internal tree views. |
| `macro-error` | `(macro-error offending-form 'bad-argument)` | Report an expansion error with a source location. |
| `expand-program` | `(expand-program '((when t 1)))` | Expand source forms, including sequential registration of top-level macros. |
| `install-macros` | `(install-macros '((defmacro one () 1)))` | Install forms into the runtime expansion context. |
| `capture-cycle-error` | `(capture-cycle-error 'callback)` | Report a rejected mutable capture that could introduce a reference cycle. |
| `abi-audit-p` | `(abi-audit-p)` | Read the compiler ABI-audit mode flag. |
| `abi-mismatch` | `(abi-mismatch '(step) '((function (fixnum) fixnum) (function (sexp) sexp)))` | Report and count a signature discrepancy. |
| `abi-audit-finish` | `(abi-audit-finish)` | Report the discrepancy count and exit with the audit result. |
| `array-borrow` | `(first-item (array-borrow a))` | Internal implicit read-only resource argument adapter. Ordinary callers pass the owner by name. |
| `%try-f64-gemm` | `(%try-f64-gemm a b (mut out) rows inner columns)` | Internal checked binary64 matrix operation for NornPy. Two read-only borrows and an exclusive output borrow. Returns false if the native backend cannot handle a valid product. |
| `widen-sexp` | `(widen-sexp 7)` | Internal automatic mixed-value adaptation. Use `to-sexp` for an explicit conversion. |
| `%iterate` | `(%iterate (if (< i 3) (progn (setq i (+ i 1)) (%again)) i))` | Compiler loop body, normally generated by core iteration macros. |
| `%again` | `(%again)` | Jump to the enclosing generated iteration, only inside `%iterate`. |
| `%struct` | `(declaim (%struct point (x fixnum)))` | Internal declaration produced by `defstruct`. |
| `%union` | `(declaim (%union shape (circle (r fixnum))))` | Internal declaration produced by `defunion`. |
| `%match-plain` | `(%match-plain x t (if (null x) 0 1))` | Generated non-case match marker with coverage information. |
| `%union-dispatch` | `(%union-dispatch shape (circle t 1) (t t 0))` | Generated typed case dispatch with an explicit default. |
| `%case-test` | `(%case-test shape circle)` | Check the case of a typed match subject. |
| `%case-field` | `(%case-field shape circle 0)` | Obtain a positional field in a known case. |
| `%case-arity` | `(%case-arity shape circle 1)` | Check the pattern's field count at compile time. |
| `%handle` | `(%handle (positive -5) failure 0)` | Generated form for handling a failing call and binding its error. |

Core-private source helpers are ordinary Norn functions loaded into the macro evaluator. For example, these calls belong in macro code with the corresponding syntax inputs, not the native function namespace of every program.

| Helper | One-line example |
|---|---|
| `map-binding-names` | `(map-binding-names '((x 1) y))` |
| `map-binding-values` | `(map-binding-values '((x 1) y))` |
| `local-function-use-p` | `(local-function-use-p '(down 3) 'down)` |
| `local-tail-bindings` | `(local-tail-bindings '(n) '(3))` |
| `local-tail-assignments` | `(local-tail-assignments '(n) bindings)` |
| `local-tail-body` | `(local-tail-body '((down 3)) 'down '(n))` |
| `local-tail-form` | `(local-tail-form '(down 3) 'down '(n))` |
| `local-entry-parameters` | `(local-entry-parameters '(n) bindings)` |
| `local-state-names` | `(local-state-names '(n) nil)` |
| `local-parameter-bindings` | `(local-parameter-bindings '(n) '(state))` |
| `local-entry-form` | `(local-entry-form '(down 3) 'down '(n) '(state) procedure)` |
| `local-entry-body` | `(local-entry-body '((down 3)) 'down '(n) '(state) procedure)` |
| `match-wild-p` | `(match-wild-p '_)` |
| `match-case-pattern-p` | `(match-case-pattern-p '(circle _))` |
| `match-irrefutable-fields-p` | `(match-irrefutable-fields-p '(_ (var x)))` |
| `match-list-pattern` | `(match-list-pattern '(1 _))` |
| `match-field-tests` | `(match-field-tests '(_) 'subject 'circle 0 1 0)` |
| `match-pattern-test` | `(match-pattern-test '(var x) 'value 'x nil)` |
| `match-clause-body` | `(match-clause-body '(_ 1) 0)` |
| `match-covering-clause-p` | `(match-covering-clause-p '((circle _) 1) 'circle)` |
| `match-covered-p` | `(match-covered-p '(((circle _) 1) (_ 0)) 'circle)` |
| `match-case-body` | `(match-case-body '(((circle _) 1)) 'subject 'circle)` |
| `match-pattern-count` | `(match-pattern-count '(_ (var x)))` |
| `match-tag-member-p` | `(match-tag-member-p 'circle '(circle square))` |
| `match-tags` | `(match-tags '(((circle _) 1) (_ 0)) nil)` |
| `match-dispatch-clauses` | `(match-dispatch-clauses '(circle) '(((circle _) 1)) 'subject)` |
| `match-plain-clauses` | `(match-plain-clauses '((1 1) (_ 0)) 'subject)` |

## Everyday Common Lisp gaps

The comparison below groups common operations by implementation dependency. **Norn library** means a useful equivalent can be implemented today as ordinary functions or macros over existing values. **Compiler/runtime** means a compatible implementation needs language, representation, primitive, host integration, or calling-convention changes. Encoding something as a list is useful but does not supply the original CL type or semantics.

| Everyday Common Lisp item | Status and reason | Can be written in Norn today? |
|---|---|---|
| `identity`, `constantly`, `complement`, `atom`, `listp`, `endp` | Missing as bundled names. Existing booleans, predicates and closures cover their common cases. | Norn library, with checked concrete function signatures where needed. |
| `fourth` through `tenth`, composite `c[ad]+r` selectors, `butlast` | Missing as public operators. Some composite selectors are private compiler functions. | Norn library for proper lists. |
| `list-length`, `copy-list`, `copy-tree`, `make-list`, `list*` | Missing or partly covered by `length`, `append`, `clone`, and `list`. | Norn library for proper lists, including a proper-tail `list*`. General dotted `list*` and circular `list-length` need runtime support. |
| `mapcan`, `notany`, `notevery` | Missing as bundled functions. The repository shows user-defined typed maps. | Norn library for specific sequence types. Destructive `mapcan`, generic sequence dispatch, and compatible keyword signatures need additional support. |
| `rassoc`, `acons`, `pairlis`, `adjoin`, `union`, `intersection`, `set-difference`, `subsetp` | Missing as bundled functions. Norn compiler has private helpers such as `memberp`. | Norn library for proper lists, including two-element entry lists. Arbitrary dotted alist entries and fully compatible keyword interfaces need changes. |
| `count`, `substitute`, `search`, `mismatch`, `elt`, `concatenate` | Missing as generic sequence APIs. | Norn library for lists and typed arrays with explicitly named or specialized variants. String operations and general CL sequence polymorphism need changes. |
| `stable-sort`, `merge`, `replace`, `fill` | Missing as bundled operations. Norn `sort` is stable and non-destructive. | Norn library for persistent lists or mutable arrays. CL destructive list behavior requires mutable cells. Array replacement and filling can use current array stores. |
| `rplaca`, `rplacd`, `nconc`, `nreverse`, `delete`, `(setf (car ...))`, `(setf (cdr ...))` | Left out on purpose. Cells are immutable and counted spines may be shared. | Compiler/runtime or a different representation. Persistent equivalents can be written today. |
| Dotted pairs, improper and cyclic lists, `#n=`/`#n#` | Left out on purpose for improper tails and cycles. The reader only implements its explicit dispatch subset. | Runtime/reader for CL objects and literal syntax. Use proper pairs represented as two-element lists or records today. |
| `flet`, full `labels` | Missing / partly working. The bundled `labels` is a local jump, not a general function namespace binding. | A lambda binding and `funcall` provide a workaround. A faithful `flet` needs lexical function-name resolution across macro expansion and `function` references, which Norn does not expose to a library macro. |
| `block`, `return-from`, `return`, `tagbody`, `go` | Missing. The compiler's iteration jump does not expose general named exits or labels. | Compiler/runtime for transparent semantics. Structured early results and tail-call state machines can be written today. |
| `catch`, `throw`, `unwind-protect` | Missing. No arbitrary nonlocal exits or user-defined unwinding scopes. | Compiler/runtime for dynamic transfer and guaranteed cleanup on arbitrary exit. Owned resources and typed returns cover narrower use cases. |
| `ecase`, `typecase`, `etypecase`, `assert`, `check-type` | Missing as bundled macros. Norn has `cond`, typed `match`, and a small set of type predicates. | Norn macros for supported literal/type guards and fatal errors. Full CL type lattice and condition/restart behavior need changes. |
| `pushnew`, `rotatef`, `shiftf`, `psetq`, `psetf` | Missing. Assignment supports only defined places. | Norn macros for variable places and selected array cases. Generalized place evaluation and multiple-value cases need compiler support. |
| `setf` expansion protocols, `defsetf`, `define-setf-expander`, `get-setf-expansion` | Missing. Places are recognized directly by the compiler. | Compiler support for extensible syntax and assignment protocols. |
| `destructuring-bind` | Missing as a runtime binding form. Macro parameters can destructure lists, and `match` can bind pattern variables. | Norn macro for proper-list destructuring. Complete CL lambda-list and error behavior need changes. |
| `macrolet`, `symbol-macrolet`, `define-symbol-macro`, `macroexpand-1`, `macro-function`, compiler macros | Missing. Top-level macro registration and repeated expansion expose no lexical macro environments or one-step expansion interface. | Compiler/macro-runtime support for compatibility. Some source transforms can instead use top-level macros. |
| `&optional`, `&key`, `&allow-other-keys`, `&aux`, macro `&whole` and `&environment` | Missing. Binding engines implement fixed declarations and final rest/body forms. | Defaults and option lists can be decoded in ordinary Norn functions or facade macros. Native calling syntax, supplied-p variables and environment objects need compiler/runtime support. |
| `values`, `values-list`, `multiple-value-bind`, `multiple-value-list`, `multiple-value-setq`, `multiple-value-call`, `multiple-value-prog1`, `nth-value` | Missing. Calls return one ordinary value. The error status word is not a second Lisp value. | Compiler/ABI changes. Return a list or struct today. |
| Dynamic specials, `special`, `progv`, `boundp`, `symbol-value`, `makunbound` | Missing. Fixed global slots and lexical variables provide no dynamic binding stack or symbol slot API. | Compiler/runtime. Explicit context passing can model a narrower use case. |
| `eval-when`, `locally`, `load-time-value`, `proclaim`, `deftype`, `defconstant` | Missing. Norn supports fixed compile-time declarations and its own macro evaluator. | Compiler support for equivalent phase, type, or constant semantics. Some lexical conveniences can be macros. |
| `eval`, `compile`, `compile-file`, `load`, REPL/environment introspection | Missing as language APIs. `nornc` compiles files externally and macro evaluation is internal. | A restricted evaluator for list syntax can be written in Norn. Full native compilation, loading, or Lisp environments need compiler/runtime or host integration. |
| `defpackage`, `in-package`, `intern`, `find-symbol`, `symbol-name`, `make-symbol`, `keywordp`, `export`, `use-package`. Property lists `get`, `remprop` | Missing. Norn resolves symbol spelling without CL packages or public symbol metadata. | Compiler/runtime for symbols and package identity. Application namespaces or symbol-to-value associations can use records/lists. |
| `ash`, `logand`, `logior`, `logxor`, `lognot`, `ldb`, `dpb`, `random`, `make-random-state` | Missing. No native bit operations or random-state primitives. | Some integer operations and deterministic generators can be encoded using arithmetic. Native word operations, host entropy, and CL state semantics need primitives/runtime. |
| Bignums, ratios, complex values, the number tower, and additional float formats | Missing. Norn provides signed 64-bit integers and one binary64 float type. | Runtime, reader, and compiler for native types and arithmetic. Software arithmetic over lists or records is possible with a different API. |
| `character`, `#\a`, `char`, `char-code`, `code-char`, `char=`, `char-upcase`, `alpha-char-p` | Missing. String access returns bytes as integers. | Runtime/reader for compatible character values and access. An application can encode characters as integers. |
| `string` conversion, `make-string`, `string-upcase`, `string-downcase`, `string-trim`, `string-equal`, `string<` and generic concatenation | Missing. Stored byte length, indexing, subsequences and typed-list joining are available. | General character construction and Common Lisp character semantics need runtime support. Specific byte-oriented comparisons can be written in Norn. |
| `array`, `vector`, `simple-vector`, `bit-vector`, `vector` constructor, `svref`, `fill-pointer`, `vector-push`, `adjust-array`, `array-dimensions` | Missing as CL types/APIs. `array-of` is fixed-size, one-dimensional and uniquely owned. | Norn library for one-dimensional fixed-size algorithms and manually flattened indexing. General ranks, shared arrays, resizing, displacement and fill pointers need compiler/runtime changes. |
| `make-hash-table`, `gethash`, `remhash`, `maphash`, `hash-table-count`, `sxhash` | Missing. No general hash-table type, general hash primitive, or key equality protocols. | Norn library for persistent maps and specialized integer-key tables. General mutable CL hash tables and portable object hashing need runtime support. |
| `copy-structure`, general structure inheritance and slot access | Missing as generic CL interfaces. Norn generates per-type copy functions and readers and uses immutable fields. | Per-type adapters and composition are possible in Norn. Compatible structure inheritance and mutation need compiler/runtime changes. |
| `defclass`, `defgeneric`, `defmethod`, `make-instance`, `slot-value`, `call-next-method`, `typep`, `subtypep`, `type-of` | Missing. Nominal structs and closed unions replace part of the data/dispatch use case. No CLOS or general runtime type algebra. | Closed dispatch can be a Norn macro on unions. Compatible classes, method combination and type introspection need compiler/runtime. |
| `handler-bind`, `handler-case`, `signal`, `cerror`, `ignore-errors`, `define-condition`, `restart-case`, `invoke-restart` | Missing. Typed failures are returned normally and fatal errors do not participate in a handler/restart protocol. | Typed wrapper macros are possible with `handle`. Dynamic conditions, resumption and restarts need compiler/runtime. |
| `format`, `princ`, `print`, `pprint`, `write-to-string`, `fresh-line` | Missing as CL printer interfaces. `prin1`, `terpri`, text `write` and low-level `emit` cover narrower output. | Simple output macros can compose existing writers. Formatting into strings, dynamic printer controls and pretty-print streams need more primitives/runtime. |
| `with-open-file`, `with-open-stream`, `read-char`, `write-line`, `write-char`, `read-byte`, `write-byte`, `file-position` | Missing as CL interfaces. Owned files automatically close, and Norn provides text and typed token readers. | Scoped open/write-text facades can be macros. Character/byte/line APIs, seeking and CL stream behavior need runtime support. |
| `read-sequence`, `write-sequence`, `listen`, `peek-char`, `unread-char`, `finish-output`, `force-output` | Missing. Generic sequence and stream-buffer APIs are absent. | A library can loop over exposed typed reader operations. Compatible stream and character control requires runtime support. |
| Pathnames, `pathname`, `parse-namestring`, `merge-pathnames`, `probe-file`, `directory`, `delete-file`, string streams and other stream classes | Missing. File opens consume host path strings. Streams are owned files or process endpoints. | Restricted application path structures are writable. Real filesystem operations and stream classes need host/runtime primitives. |
| `read-from-string`, `read-preserving-whitespace`, `set-macro-character`, `copy-readtable`, `*readtable*`, non-decimal literal dispatch | Missing. Reader behavior is fixed and `#'` is the only dispatch syntax. | Restricted parsers over list/byte representations are possible. Full string/stream reader, custom readtables and CL dispatch require reader/runtime changes. |
| Block comments (`#\|`), `#:` uninterned symbols, `#+`/`#-` feature conditionals, `#.` read-time evaluation, `#(` vector literals | Missing. No general reader dispatch. Core `compiler-bootstrap` is a separate macro for seed/native selection. | Reader/compiler changes for these spellings. Source macros can sometimes replace feature conditionals with a different syntax. |
| Timers, `time`, `get-universal-time`, `get-internal-real-time`, portable environment/FFI libraries | Missing from the language surface. Runtime implementation uses host facilities internally but exposes no general process or foreign-call API. | Host/runtime integration. `command-line-arguments` is the existing narrow process interface. |

Examples of user-space translations are in the [core macro library](core-macros.norn), the [generic map test](tests/specialization.norn), the [pattern matcher](examples/pattern-matcher.norn), and the [data processing examples](examples/README.md). Rejection behavior is documented by [compiler tests](tests/check.sh), [array rejections](tests/array-rejections.sh), [aggregate rejections](tests/aggregate-rejections.sh), and [effect rejections](tests/effect-rejections.sh).

## Other Common Lisp compatibility differences

The per-item tables above identify the shared names with changed contracts. The following differences cut across several names and matter when porting programs.

- **Reader names and tokens.** Norn's ordinary reader folds unescaped names to lowercase, Common Lisp's standard readtable upcases them, and bars preserve spelling in Norn. Colons have no Common Lisp package/keyword semantics, although literal tokens such as `:write`, `:append`, `:when` and `:element-type` are recognized in the corresponding forms. A token like `cl:car` does not designate Common Lisp's `CAR`. Norn recognizes signed decimal integers, decimal/exponent binary64 tokens, and `+inf.0`, `-inf.0`, and `+nan.0`. Unsupported numeric-looking tokens such as `1/2` are errors. Escape numeric spellings with bars to use them as symbols. Bar escaping and string escapes use Norn's byte reader, not a configurable Common Lisp readtable. [Norn reader](norn_runtime.h) · [Common Lisp character syntax](https://www.lispworks.com/documentation/HyperSpec/Body/02_ad.htm)
- **Truth and single results.** The usual `nil` truth rule remains, including truth for integer zero. Norn's `if`, `progn`, `cond`, `and`, `or`, `let`, `let*`, `when`, `unless`, function calls, and macro expansion carry one result. Common Lisp can propagate multiple values through relevant positions. [Norn core macros](core-macros.norn) · [Common Lisp evaluation](https://www.lispworks.com/documentation/HyperSpec/Body/03_ab.htm)
- **Object identity and mutation.** `eq`, `eql`, and `equal` use Norn's word/boxed representations as described above. `cons`, `list`, `car`, `cdr`, `append`, `consp`, and the `list` type never expose the general mutable/dotted CL list model. Norn also rejects shared mutable captures that could form cycles, restrictions that affect `lambda`, `let`, `setq`, and `setf`. [Norn reference counting and typed lists](DESIGN.md)
- **Functions and globals.** A named call uses the separate function namespace, but `function`, `funcall`, `apply`, `lambda`, `defun`, `labels`, and `ftype` operate under Norn's arity, representation and ownership checking. `defvar` and `defparameter` create plain global storage, not dynamic special bindings. Quoted function-name symbols are not general runtime designators. [Norn type and ownership checks](bootstrap.norn)
- **Typed declarations are part of the ABI.** Norn's `declare`, `declaim`, `type`, `ftype`, and `the` affect static checking and representation, including `:fails` and exclusive/moving borrows. Common Lisp type declaration syntax does not know these extensions or Norn's nominal type identity. [Norn calling convention](DESIGN.md)
- **Arrays and records.** `make-array`, `aref`, `length`, and array `setf` use lexical resource ownership. `defstruct` produces positional `make-*`, immutable readers, a predicate and named-field `copy-*`. Identical-looking CL generated names can accept different arguments or permit mutation. [Norn array and record design](DESIGN.md)
- **Printing, input, files and errors.** `read`, `write`, `prin1`, `terpri`, `open`, `close`, and `error` expose a small set of direct signatures. There are no dynamic stream or printing variables. `error` is fatal and the typed `try`/`handle` path is a distinct return protocol. [Norn file operations](DESIGN.md)
- **Macro context.** `defmacro`, `macroexpand`, `gensym`, backquote and lambda-list markers operate on Norn's syntax values with a separate evaluator. In particular, Norn's outer macro expansion returns only the expanded form, and generated names do not expose the CL counter, prefix, or symbol-package APIs. [Norn macro evaluator](macro_runtime.h)
