#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$root"
export NORN_CC="${CC:-cc}"
export NORN_ARCH="${NORN_ARCH:-$(uname -m)}"

if grep -in 'arena' nornc.c bootstrap.norn native_runtime.c norn_runtime.h macro_runtime.h benchmarks/audit/run.py; then
    echo 'found an arena in compiler or runtime sources' >&2
    exit 1
fi

link_program() {
    "$NORN_CC" -arch "$NORN_ARCH" "$1" build/norn-runtime.o -o "$2"
}

check_program() {
    ./nornc "$1" -o "$tmp/program.o"
    link_program "$tmp/program.o" "$tmp/program"
    "$tmp/program" > "$tmp/actual"
    cmp "$tmp/expected" "$tmp/actual"
}

reject() {
    rm -f "$tmp/rejected.o"
    if ./nornc -o "$tmp/rejected.o" 2> "$tmp/error"; then
        echo "unexpected successful compilation" >&2
        exit 1
    fi
    test ! -e "$tmp/rejected.o"
    grep -F "$1" "$tmp/error" >/dev/null
}

python3 tests/guard-limits.py

# Exercise the C seed directly, including closures called after their defining frames return.
./build/norn-seed tests/bootstrap-bindings.norn > "$tmp/bootstrap-bindings.c"
grep -E 'Env local[0-9]+.*\.value = args\[' "$tmp/bootstrap-bindings.c" >/dev/null
grep -E 'Env local[0-9]+.*\.value = e[0-9]+\(env\)' "$tmp/bootstrap-bindings.c" >/dev/null
grep -E 'env = bind_value\(env, [0-9]+, args\[' "$tmp/bootstrap-bindings.c" >/dev/null
grep -E 'env = bind_value\(env, [0-9]+, e[0-9]+\(env\)' "$tmp/bootstrap-bindings.c" >/dev/null
"$NORN_CC" -arch "$NORN_ARCH" -O1 -std=c17 ${CPPFLAGS:-} -I. -Ibuild \
    "$tmp/bootstrap-bindings.c" -o "$tmp/bootstrap-bindings"
"$tmp/bootstrap-bindings" > "$tmp/actual"
printf '%s\n' '(10 11 22 33 12 24 36)' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

printf '%s\n' '(0 1 7 -7 -7 5 9 24 10)' \
    '(t t t t t t t t t t t t t t t t nil nil nil nil nil)' \
    '(nil 321)' '(6 123)' > "$tmp/expected"
check_program tests/operators.norn
reject 'numeric operator needs at least one argument' <<'NORN'
(-)
NORN
reject 'numeric operator needs at least one argument' <<'NORN'
(/=)
NORN
for expression in '(- -9223372036854775808)' '(+ 9223372036854775807 1 -1)' '(* 9223372036854775807 2 0)'; do
    printf '%s\n' "$expression" | ./nornc -o "$tmp/operator-overflow"
    if "$tmp/operator-overflow" > "$tmp/actual" 2> "$tmp/error"; then
        echo 'expected integer overflow' >&2
        exit 1
    fi
    grep -F 'integer overflow' "$tmp/error" >/dev/null
done

cat tests/everyday-basics.expected > "$tmp/expected"
check_program tests/everyday-basics.norn

for expression in '(1+ 41)' '(+ 41 1)'; do
    printf '%s\n' "$expression" | ./nornc > "$tmp/inline-$expression.ll"
done
cmp "$tmp/inline-(1+ 41).ll" "$tmp/inline-(+ 41 1).ll"
for expression in '(not (read))' '(null (read))'; do
    printf '%s\n' "$expression" | ./nornc > "$tmp/inline-$expression.ll"
done
cmp "$tmp/inline-(not (read)).ll" "$tmp/inline-(null (read)).ll"
if grep -E '^define internal tailcc .*@norn_function_' "$tmp/inline-(1+ 41).ll" >/dev/null; then
    echo 'unexpected library function in an inline-only program' >&2
    exit 1
fi
printf '%s\n' '(abs -9223372036854775808)' | ./nornc -o "$tmp/abs-overflow"
if "$tmp/abs-overflow" > "$tmp/actual" 2> "$tmp/error"; then
    echo 'expected abs to overflow' >&2
    exit 1
fi
grep -F 'integer overflow' "$tmp/error" >/dev/null

./nornc tests/everyday-lists.norn -o "$tmp/everyday-lists.o"
link_program "$tmp/everyday-lists.o" "$tmp/everyday-lists"
(ulimit -s 256; python3 tests/everyday-lists.py "$tmp/everyday-lists")
(ulimit -s 256; python3 tests/everyday-lists.py "$tmp/everyday-lists" --large)

./nornc tests/generic-lists.norn > "$tmp/generic-lists.ll"
grep -F 'private constant { i64, ptr, i64 }' "$tmp/generic-lists.ll" >/dev/null
if grep -F 'call ptr @nr_checked_list' "$tmp/generic-lists.ll" >/dev/null; then
    echo 'generic list fixture copied a spine through checked-list' >&2
    exit 1
fi
./nornc tests/generic-lists.norn -o "$tmp/generic-lists.o"
link_program "$tmp/generic-lists.o" "$tmp/generic-lists"
cat > "$tmp/expected" <<'OUT'
(2 3)
3
(1 2 3)
(2 4 6)
4
(9223372036854775807 -9223372036854775808)
(1 "two")
(("a") nil ("b" "c"))
(1 2)
(t t t)
(1 2 2 2 1 t)
(1 2 1)
(1 2 1)
(2 20)
((3 2) (2) (3 1 1) (3 2 1))
(nil 3 24)
(1 2 1 3)
9
(1 2)
(2 5)
(1 2)
t
t
(1 2)
OUT
"$tmp/generic-lists" > "$tmp/actual"
cmp "$tmp/expected" "$tmp/actual"

cat > "$tmp/reduce-arithmetic.norn" <<'NORN'
(prin1 (reduce #'+ (the (list-of fixnum) nil))) (terpri)
(prin1 (reduce #'* (the (list-of float) nil))) (terpri)
(prin1 (reduce #'+ '(100 20 -4))) (terpri)
(prin1 (reduce #'* '(2.0 3.0 4.0) :initial-value 0.5)) (terpri)
(prin1 (reduce #'+ '(1e16 -1e16 1.0))) (terpri)
NORN
./nornc "$tmp/reduce-arithmetic.norn" > "$tmp/reduce-arithmetic.ll"
if grep -F 'call { ptr, ptr } @nr_word_target' "$tmp/reduce-arithmetic.ll" >/dev/null; then
    echo 'arithmetic reduce used indirect dispatch' >&2
    exit 1
fi
./nornc "$tmp/reduce-arithmetic.norn" -o "$tmp/reduce-arithmetic.o"
link_program "$tmp/reduce-arithmetic.o" "$tmp/reduce-arithmetic"
"$tmp/reduce-arithmetic" > "$tmp/actual"
printf '%s\n' 0 1.0 116 12.0 1.0 > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

reject 'specialize expects a declared generic function' <<'NORN'
(reverse '(1 2))
(specialize %reverse-onto (fixnum))
NORN

./nornc - -o "$tmp/archived-append" <<'NORN'
(defun old-style-append (left right) (append left right))
(prin1 (old-style-append '(one two) '(three)))
(terpri)
NORN
printf '%s\n' '(one two three)' > "$tmp/expected"
"$tmp/archived-append" > "$tmp/actual"
cmp "$tmp/expected" "$tmp/actual"

./nornc bootstrap.norn -o "$tmp/stage3.o"
file "$tmp/stage3.o" | grep -F "Mach-O 64-bit object $NORN_ARCH" >/dev/null
cmp build/norn-stage2.o "$tmp/stage3.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/stage3.o" build/norn-driver.o -o "$tmp/stage3"
"$tmp/stage3" examples/smoke.norn -o "$tmp/stage3-smoke.o"
link_program "$tmp/stage3-smoke.o" "$tmp/stage3-smoke"
"$tmp/stage3-smoke" > "$tmp/actual"
printf '%s\n' '(42 t (norn (works) -7) 21)' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

# Project discovery starts at the entry file and stops at the nearest manifest.
mkdir -p "$tmp/project/src/nested" "$tmp/unrelated"
printf '%s\n' '(prin1 42)' > "$tmp/project/src/nested/main.norn"
printf '%s\n' '(project outer (dependencies standard))' > "$tmp/project/norn.project"
(cd "$tmp/unrelated" && "$root/nornc" ../project/src/nested/main.norn) > "$tmp/project-from-away.ll"
./nornc "$tmp/project/src/nested/main.norn" > "$tmp/project-from-root.ll"
test -s "$tmp/project-from-away.ll"
test -s "$tmp/project-from-root.ll"
printf '%s\n' '(not-a-project nested)' > "$tmp/project/src/norn.project"
if ./nornc "$tmp/project/src/nested/main.norn" > "$tmp/invalid.ll" 2> "$tmp/error"; then
    echo 'expected the invalid nearest project manifest to fail' >&2
    exit 1
fi
grep -F 'src/norn.project:1: expected a (project NAME ...) manifest' "$tmp/error" >/dev/null
printf '%s\n' '(project nested)' '(project extra)' > "$tmp/project/src/norn.project"
if ./nornc "$tmp/project/src/nested/main.norn" > "$tmp/invalid.ll" 2> "$tmp/error"; then
    echo 'expected an extra project form to fail' >&2
    exit 1
fi
grep -F 'src/norn.project:2: expected one project manifest form' "$tmp/error" >/dev/null

# Report local module graph errors at the import that led to them.
mkdir -p "$tmp/modules/src/modules"
printf '%s\n' '(project modules)' > "$tmp/modules/norn.project"
printf '%s\n' '; Entry point' '(import (local report) :as report)' > "$tmp/modules/src/main.norn"
reject_module_graph() {
    if ./nornc "$tmp/modules/src/main.norn" > "$tmp/invalid.ll" 2> "$tmp/error"; then
        echo 'expected a local module graph diagnostic' >&2
        exit 1
    fi
    grep -F "$1" "$tmp/error" >/dev/null
    test ! -s "$tmp/invalid.ll"
}
reject_module_graph "src/main.norn:2: expected local module at $(cd "$tmp/modules" && pwd -P)/src/modules/report.norn"

printf '%s\n' '(import (local format) :as format)' > "$tmp/modules/src/modules/report.norn"
printf '%s\n' '; Shared formatting' '(import (local report) :as report)' > "$tmp/modules/src/modules/format.norn"
reject_module_graph 'src/modules/format.norn:2: circular import: report -> format -> report'

printf '%s\n' '(defun' > "$tmp/modules/src/modules/format.norn"
reject_module_graph 'src/modules/format.norn:2: unterminated list'

cat > "$tmp/modules/src/modules/format.norn" <<'NORN'
(export offset)
(prin1 'shared-ready)
(terpri)
(declaim (ftype (function (fixnum) fixnum) offset))
(defun offset (x) (+ x 1))
NORN
cat > "$tmp/modules/src/modules/report.norn" <<'NORN'
(import (local format) :only (offset))
(export render)
(defun helper (x) (* x 2))
(declaim (ftype (function (fixnum) fixnum) helper render))
(defun render (x) (helper (offset x)))
(prin1 'report-ready)
(terpri)
NORN
cat > "$tmp/modules/src/modules/summary.norn" <<'NORN'
(import (local format) :as fmt)
(export render)
(declaim (ftype (function (fixnum) fixnum) helper render))
(defun helper (x) (* x 3))
(defun render (x) (helper (fmt:offset x)))
(prin1 'summary-ready)
(terpri)
NORN
cat > "$tmp/modules/src/main.norn" <<'NORN'
(import (local report) :as report)
(import (local summary) :only (render))
(prin1 (list (report:render 6) (render 6) (funcall #'report:render 2) 'report:helper))
(terpri)
NORN
./nornc "$tmp/modules/src/main.norn" -o "$tmp/local-modules"
"$tmp/local-modules" > "$tmp/modules/actual"
printf '%s\n' shared-ready report-ready summary-ready '(14 21 6 report:helper)' > "$tmp/modules/expected"
cmp "$tmp/modules/expected" "$tmp/modules/actual"

printf '%s\n' '(report:helper 42)' >> "$tmp/modules/src/main.norn"
reject_module_graph 'src/main.norn:5: module report does not export helper'

cat > "$tmp/modules/src/main.norn" <<'NORN'
(import (local report) :only (render))
(import (local summary) :only (render))
NORN
reject_module_graph 'src/main.norn:2: import render conflicts between report and summary'

# Later compiler diagnostics retain the imported source path after expansion.
cat > "$tmp/modules/src/main.norn" <<'NORN'
(import (local report) :as report)
(prin1 (report:render))
NORN
cat > "$tmp/modules/src/modules/report.norn" <<'NORN'
(export render)
(declaim (ftype (function () fixnum) render))
(defun render () "wrong type")
NORN
reject_module_graph 'src/modules/report.norn:3:'
grep -F 'return type does not match ftype' "$tmp/error" >/dev/null

cat > "$tmp/modules/src/modules/report.norn" <<'NORN'
(export render)
(defun render ()
  (when))
NORN
reject_module_graph 'src/modules/report.norn:3:'


# Imported macros resolve literal references where they were defined.
cat > "$tmp/modules/src/modules/report.norn" <<'NORN'
(export wrap build-call checked)
(defun helper (x) (+ x 10))
(defun syntax-helper (x) (list 'helper x))
(defmacro hidden (x) `(helper ,x))
(defmacro wrap (x) `(hidden ,x))
(defmacro build-call (x) (syntax-helper x))
(defmacro checked (x) (macro-error x '|invalid report macro input|))
NORN
cat > "$tmp/modules/src/main.norn" <<'NORN'
(import (local report) :as report :only (build-call))
(defun helper (x) (+ x 1))
(defun cons (head tail) (error 'unexpected-caller-cons))
(prin1 (list (report:wrap (helper 5)) (build-call (helper 2)) 'helper))
(terpri)
NORN
./nornc "$tmp/modules/src/main.norn" -o "$tmp/local-module-macros"
"$tmp/local-module-macros" > "$tmp/modules/actual"
printf '%s\n' '(16 13 helper)' > "$tmp/modules/expected"
cmp "$tmp/modules/expected" "$tmp/modules/actual"

printf '%s\n' '(report:hidden 42)' >> "$tmp/modules/src/main.norn"
reject_module_graph 'src/main.norn:6: module report does not export hidden'

cat > "$tmp/modules/src/main.norn" <<'NORN'
(import (local report) :as report)
(report:checked 42)
NORN
reject_module_graph 'src/main.norn:2: invalid report macro input'
grep -F 'src/main.norn:2: note: macro called here' "$tmp/error" >/dev/null
grep -F 'src/modules/report.norn:7: note: macro defined here' "$tmp/error" >/dev/null


# Re-exporting a nominal type preserves identity and keeps operations private.
cat > "$tmp/modules/src/modules/report.norn" <<'NORN'
(export result create read-result wrap box make-box)
(defstruct result (value fixnum))
(defstruct (box element) (value element))
(declaim (ftype (function (fixnum) result) create)
         (ftype (function (result) fixnum) read-result))
(defun create (n) (make-result n))
(defun read-result (item) (result-value item))
(defmacro wrap (x) `(read-result ,x))
NORN
cat > "$tmp/modules/src/modules/summary.norn" <<'NORN'
(export result make-result)
(defstruct result (value fixnum))
NORN
cat > "$tmp/modules/src/modules/api.norn" <<'NORN'
(import (local report) :as report)
(export (report:result :as report-result)
        (report:create :as create)
        (report:read-result :as value)
        (report:wrap :as wrap)
        (report:box :as boxed)
        (report:make-box :as make-box))
NORN
cat > "$tmp/modules/src/main.norn" <<'NORN'
(import (local api) :as api :only (report-result))
(import (local summary) :as summary)
(declaim (ftype (function (report-result) fixnum) extract))
(defun extract (x) (api:value (the api:report-result x)))
(declaim (ftype (function () (api:boxed fixnum)) boxed))
(defun boxed () (api:make-box 9))
(boxed)
(prin1 (list (extract (api:create 42)) (api:wrap (api:create 17))))
(terpri)
NORN
cp "$tmp/modules/src/main.norn" "$tmp/modules/main-good.norn"
./nornc "$tmp/modules/src/main.norn" -o "$tmp/local-module-types"
"$tmp/local-module-types" > "$tmp/modules/actual"
printf '%s\n' '(42 17)' > "$tmp/modules/expected"
cmp "$tmp/modules/expected" "$tmp/modules/actual"

printf '%s\n' '(extract (summary:make-result 42))' >> "$tmp/modules/src/main.norn"
reject_module_graph 'argument type mismatch'

cp "$tmp/modules/main-good.norn" "$tmp/modules/src/main.norn"
printf '%s\n' '(import (local report) :as report)' '(report:make-result 42)' >> "$tmp/modules/src/main.norn"
reject_module_graph 'module report does not export make-result'


# Union cases retain their identity through qualified imports and re-exports.
cat > "$tmp/modules/src/modules/report.norn" <<'NORN'
(export result ok create checked)
(defunion (result item)
  (ok (value item))
  (hidden (value item)))
(declaim (ftype (function (fixnum) (result fixnum)) create)
         (ftype (function (fixnum) fixnum :fails (result fixnum)) checked))
(defun create (x) (make-ok x))
(defun checked (x) (fail (make-hidden x)))
NORN
cat > "$tmp/modules/src/modules/summary.norn" <<'NORN'
(export result ok make-ok)
(defunion result (ok (value fixnum)))
NORN
cat > "$tmp/modules/src/modules/api.norn" <<'NORN'
(import (local report) :as report)
(export (report:result :as public-result)
        (report:ok :as ready)
        (report:create :as create)
        (report:checked :as checked))
NORN
cat > "$tmp/modules/src/main.norn" <<'NORN'
(import (local api) :as api :only (ready))
(import (local report) :as report)
(import (local summary) :as summary)
(declaim (ftype (function ((api:public-result fixnum)) fixnum) extract))
(defun extract (item)
  (match item
    ((ready (var value)) :when (< value 0) 0)
    ((report:ok (var value)) value)
    (_ -1)))
(prin1 (list (extract (api:create 42))
             (handle (api:checked 17)
               ((api:ready (var value)) value)
               (_ 99))))
(terpri)
NORN
cp "$tmp/modules/src/main.norn" "$tmp/modules/main-unions.norn"
./nornc "$tmp/modules/src/main.norn" -o "$tmp/local-module-unions"
"$tmp/local-module-unions" > "$tmp/modules/actual"
printf '%s\n' '(42 99)' > "$tmp/modules/expected"
cmp "$tmp/modules/expected" "$tmp/modules/actual"

printf '%s\n' '(match (api:create 42) ((summary:ok _) 1) (_ 0))' >> "$tmp/modules/src/main.norn"
reject_module_graph 'unknown union case in match'

cp "$tmp/modules/main-unions.norn" "$tmp/modules/src/main.norn"
printf '%s\n' '(match (api:create 42) ((report:hidden _) 1) (_ 0))' >> "$tmp/modules/src/main.norn"
reject_module_graph 'module report does not export hidden'

cp "$tmp/modules/main-unions.norn" "$tmp/modules/src/main.norn"
printf '%s\n' '(report:make-ok 42)' >> "$tmp/modules/src/main.norn"
reject_module_graph 'module report does not export make-ok'


# Re-exported globals share one binding. Lexical names shadow selective imports.
cat > "$tmp/modules/src/modules/report.norn" <<'NORN'
(export counter current-counter read-counter)
(declaim (type fixnum counter))
(defparameter counter 10)
(defvar counter 99)
(defvar hidden 7)
(defmacro current-counter () 'counter)
(defun read-counter () counter)
NORN
cat > "$tmp/modules/src/modules/summary.norn" <<'NORN'
(export counter)
(declaim (type fixnum counter))
(defvar counter 40)
NORN
cat > "$tmp/modules/src/modules/api.norn" <<'NORN'
(import (local report) :as report)
(export (report:counter :as count))
NORN
cat > "$tmp/modules/src/main.norn" <<'NORN'
(import (local api) :as api :only (count))
(import (local report) :as report)
(import (local summary) :as summary)
(defun parameter-value (count) (setq count (+ count 1)) count)
(declaim (type fixnum io-failure)
         (ftype (function () fixnum) read-failure-code))
(defvar io-failure 80)
(defun read-failure-code ()
  (match (make-io-failure 'read 8)
    ((io-failure _ (var code)) (+ io-failure code))))
(prin1 (list count summary:counter))
(terpri)
(setq api:count 20)
(setf count 21)
(prin1 (list api:count report:counter (report:read-counter)
             (let* ((count (+ count 1))) (setf count (+ count 1)) count)
             (parameter-value 90)
             (funcall (lambda (count) count) 100)
             (let* ((counter 70)) (list (report:current-counter) counter))
             (read-failure-code)
             'api:count))
(terpri)
NORN
./nornc "$tmp/modules/src/main.norn" -o "$tmp/local-module-globals"
"$tmp/local-module-globals" > "$tmp/modules/actual"
printf '%s\n' '(10 40)' '(21 21 21 23 91 100 (21 70) 88 api:count)' > "$tmp/modules/expected"
cmp "$tmp/modules/expected" "$tmp/modules/actual"

printf '%s\n' '(setf report:hidden 42)' >> "$tmp/modules/src/main.norn"
reject_module_graph 'module report does not export hidden'


# Build offline against a locked vendored package and its local dependency.
package_project="$tmp/locked-project"
vendor="$package_project/packages/standard"
vendor_modules="$vendor/libraries/formats/src/modules"
transitive="$package_project/packages/codec"
codec_modules="$transitive/libraries/core/src/modules"
sibling_modules="$vendor/libraries/shared/src/modules"
mkdir -p "$package_project/src/modules" "$vendor_modules" "$codec_modules" "$sibling_modules"
cat > "$package_project/norn.project" <<'NORN'
(project demo
  (dependencies (standard :version "0.4.0" :source (git "https://example.invalid/standard.git"))))
NORN
cat > "$vendor/norn.project" <<'NORN'
(package standard
  (version "0.4.0")
  (dependencies (codec :version "1.0.0" :source (git "https://example.invalid/codec.git")))
  (public-modules (json (formats json-core))))
NORN
cat > "$vendor_modules/json-core.norn" <<'NORN'
(import (local support) :only (render))
(export encode)
(defun encode (x) (render x))
NORN
cat > "$vendor_modules/support.norn" <<'NORN'
(import (standard shared helpers) :only (bump))
(export render)
(defun render (x) (bump x))
NORN
cat > "$sibling_modules/helpers.norn" <<'NORN'
(import (codec core increment) :only (increment))
(export bump)
(defun bump (x) (increment x))
NORN
printf '%s\n' '(package codec (version "1.0.0"))' > "$transitive/norn.project"
printf '%s\n' '(export increment)' '(defun increment (x) (+ x 1))' > "$codec_modules/increment.norn"
printf '%s\n' '(export render)' '(defun render (x) (+ x 100))' > "$package_project/src/modules/support.norn"
cat > "$package_project/src/main.norn" <<'NORN'
(import standard:json)
(import (standard formats) (json-core :only (encode)))
(import (local support) :as support)
(prin1 (list (json:encode 41) (encode 16) (support:render 1)))
(terpri)
NORN
digest=$(python3 tools/package_digest.py "$vendor")
codec_digest=$(python3 tools/package_digest.py "$transitive")
cat > "$package_project/norn.lock" <<NORN
(lock (format 1)
  (packages
    (standard :version "0.4.0"
              :source (git "https://example.invalid/standard.git" :commit "0123456789012345678901234567890123456789")
              :digest (sha256 "$digest")
              :dependencies (codec))
    (codec :version "1.0.0"
           :source (git "https://example.invalid/codec.git" :commit "0123456789012345678901234567890123456789")
           :digest (sha256 "$codec_digest")
           :dependencies ())))
NORN
(cd "$tmp/unrelated" && "$root/nornc" "$package_project/src/main.norn" -o "$package_project/app")
"$package_project/app" > "$package_project/actual"
printf '%s\n' '(42 17 101)' > "$package_project/expected"
cmp "$package_project/expected" "$package_project/actual"

reject_locked_package() {
    if ./nornc "$package_project/src/main.norn" > "$package_project/invalid.ll" 2> "$tmp/error"; then
        echo 'expected a package verification diagnostic' >&2
        exit 1
    fi
    grep -F "$1" "$tmp/error" >/dev/null
    test ! -s "$package_project/invalid.ll"
}

cp "$package_project/norn.project" "$package_project/project-original"
sed 's/0.4.0/0.5.0/' "$package_project/project-original" > "$package_project/norn.project"
reject_locked_package 'norn.lock is stale'
mv "$package_project/project-original" "$package_project/norn.project"

mv "$vendor" "$package_project/standard-hidden"
reject_locked_package 'missing vendored package'
mv "$package_project/standard-hidden" "$vendor"


cp "$package_project/norn.lock" "$package_project/lock-original"
sed 's/:dependencies (codec)/:dependencies ()/' "$package_project/lock-original" > "$package_project/norn.lock"
reject_locked_package 'norn.lock is missing a transitive package dependency'
mv "$package_project/lock-original" "$package_project/norn.lock"

cp "$package_project/src/main.norn" "$package_project/main-original"
printf '%s\n' '(import (codec core increment))' >> "$package_project/src/main.norn"
reject_locked_package 'external import requires a declared dependency'
mv "$package_project/main-original" "$package_project/src/main.norn"

printf '%s\n' '; local edit' >> "$vendor_modules/support.norn"
reject_locked_package 'vendored package content digest does not match norn.lock'

python3 tests/package-add.py

version=$(sed -n 's/^#define NORN_VERSION "\(.*\)"$/\1/p' norn_version.h)
test -n "$version"
test "$(./nornc --version)" = "$version"

# Exercise the one-command link through PATH and from outside the checkout.
(cd "$tmp" && PATH="$root:$PATH" nornc "$root/examples/smoke.norn" -o "./smoke program") > "$tmp/compiler-stdout" 2> "$tmp/compiler-progress"
test ! -s "$tmp/compiler-stdout"
grep -F 'nornc: checking and emitting LLVM IR' "$tmp/compiler-progress" >/dev/null
grep -F 'nornc: compiling native object' "$tmp/compiler-progress" >/dev/null
grep -F 'nornc: linking executable' "$tmp/compiler-progress" >/dev/null
grep -F 'nornc: built ./smoke program' "$tmp/compiler-progress" >/dev/null
"$tmp/smoke program" > "$tmp/actual"
cmp "$tmp/expected" "$tmp/actual"

# Exercise constants, closures, and calls with more arguments than registers.
# Compile the public LLVM IR output independently.
cat > "$tmp/native-ir.norn" <<'NORN'
(defun pack (a b c d e f g h i) (list a b c d e f g h i))
(defun make-call (a) (lambda (b) (pack a b 3 4 5 6 7 8 'nine)))
(prin1 (funcall (make-call -9223372036854775808) (+ 1 1)))
(terpri)
NORN
./nornc "$tmp/native-ir.norn" > "$tmp/native-ir.ll"
"$NORN_CC" -arch "$NORN_ARCH" -O3 -x ir -Wno-override-module -c "$tmp/native-ir.ll" -o "$tmp/native-ir.o"
link_program "$tmp/native-ir.o" "$tmp/native-ir"
"$tmp/native-ir" > "$tmp/actual"
printf '%s\n' '(-9223372036854775808 2 3 4 5 6 7 8 nine)' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

printf '%s\n' '(10 after 4 5 7 t nil changed 3 1 nil nil t t (mixedcase |MixedCase| |two words| |123|))' > "$tmp/expected"
check_program tests/common-lisp.norn
printf '%s\n' '(t t ((1 2) (1 2)) (1 2) 1 (1 2))' '((3) (1 2) (1 2))' > "$tmp/expected"
check_program tests/shared-lists.norn

./nornc tests/borrowed-parameters.norn > "$tmp/borrowed-parameters.ll"
grep -F 'musttail call tailcc i64 @norn_borrowed_0(' "$tmp/borrowed-parameters.ll" >/dev/null
grep -F 'musttail call tailcc i64 @norn_borrowed_1(' "$tmp/borrowed-parameters.ll" >/dev/null
grep -F 'ptr @norn_function_2' "$tmp/borrowed-parameters.ll" >/dev/null
if grep -Eq '^define internal tailcc .* @norn_function_[01]\(' "$tmp/borrowed-parameters.ll"; then
    echo 'found an unused owned entry for a borrowed-only function' >&2
    exit 1
fi
./nornc tests/borrowed-parameters.norn -o "$tmp/borrowed-parameters.o"
link_program "$tmp/borrowed-parameters.o" "$tmp/borrowed-parameters"
(ulimit -s 256; "$tmp/borrowed-parameters") > "$tmp/actual"
printf '%s\n' '(first first last first)' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

reject 'expected a binding name' <<'NORN'
(let* ((xs (list 1))) (setf (car xs) 2))
NORN
reject 'unbound symbol' <<'NORN'
(let* ((x unknown)) x)
NORN
reject 'duplicate parameter' <<'NORN'
(lambda (x x) x)
NORN
reject 'argument type mismatch' <<'NORN'
(+ 'norn 1)
NORN
reject 'application expects a function' <<'NORN'
(funcall (if t 3 'norn) 4)
NORN
reject 'wrong number of arguments' <<'NORN'
(defun unary (x) x)
(unary)
NORN

# An explicit move on a predicate-refined Copy value leaves it available.
./nornc -o "$tmp/refined.o" <<'NORN'
(defun duplicate-copy (x)
  (cond ((integerp x) (list (move x) x))
        ((symbolp x) (list (move x) x))))
(prin1 (list (duplicate-copy 42) (duplicate-copy 'norn)))
(terpri)
NORN
link_program "$tmp/refined.o" "$tmp/refined"
"$tmp/refined" > "$tmp/actual"
printf '%s\n' '((42 42) (norn norn))' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

# Mixed lists returned by read can be shared too.
./nornc -o "$tmp/dynamic.o" <<'NORN'
(defun take-twice (x) (list x x))
(prin1 (take-twice (read)))
(terpri)
NORN
link_program "$tmp/dynamic.o" "$tmp/dynamic"
printf '%s\n' '42' | "$tmp/dynamic" > "$tmp/actual"
printf '%s\n' '(42 42)' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"
printf '%s\n' '(1 2)' | "$tmp/dynamic" > "$tmp/actual"
printf '%s\n' '((1 2) (1 2))' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

# A form can straddle a bulk-read boundary. Raw stdin reads must also
# receive bytes already buffered by the form reader.
cat > "$tmp/buffered-reader.norn" <<'NORN'
(prin1 (read)) (terpri)
(try (write (mut (standard-output)) (try (read (mut (standard-input))))))
(prin1 (end-of-input-p (read))) (terpri)
NORN
./nornc "$tmp/buffered-reader.norn" -o "$tmp/buffered-reader.o"
link_program "$tmp/buffered-reader.o" "$tmp/buffered-reader"
python3 -c 'print(" " * 65534 + "(123 456) remaining text")' > "$tmp/reader-input"
printf '(123 456)\nremaining text\nt\n' > "$tmp/expected"
"$tmp/buffered-reader" < "$tmp/reader-input" > "$tmp/actual"
cmp "$tmp/expected" "$tmp/actual"
cat "$tmp/reader-input" | "$tmp/buffered-reader" > "$tmp/actual"
cmp "$tmp/expected" "$tmp/actual"

cat > "$tmp/interactive-reader.norn" <<'NORN'
(emit '|first> |)
(prin1 (read)) (terpri)
(emit '|second> |)
(prin1 (read)) (terpri)
NORN
./nornc "$tmp/interactive-reader.norn" -o "$tmp/interactive-reader.o"
link_program "$tmp/interactive-reader.o" "$tmp/interactive-reader"
python3 tests/interactive-reader.py "$tmp/interactive-reader"

cat > "$tmp/reader-tokens.norn" <<'NORN'
(let* ((value (read)))
  (loop while (null (end-of-input-p value)) do
    (prin1 value) (terpri)
    (setq value (read))))
NORN
./nornc "$tmp/reader-tokens.norn" -o "$tmp/reader-tokens.o"
link_program "$tmp/reader-tokens.o" "$tmp/reader-tokens"
python3 tests/reader-tokens.py "$tmp/reader-tokens"

cat > "$tmp/unsupported-number.norn" <<'NORN'
(defmacro unsupported-number ()
  '.5)
NORN
for compiler in ./nornc ./build/norn-seed; do
    if "$compiler" "$tmp/unsupported-number.norn" > "$tmp/actual" 2> "$tmp/error"; then
        echo 'expected unsupported number in macro source' >&2
        exit 1
    fi
    grep -F 'unsupported-number.norn:2: unsupported number: .5' "$tmp/error" >/dev/null
done


./nornc tests/typed-reader.norn -o "$tmp/typed-reader.o"
link_program "$tmp/typed-reader.o" "$tmp/typed-reader"
python3 tests/typed-reader.py "$tmp/typed-reader"
./nornc tests/raw-line.norn -o "$tmp/raw-line"
python3 tests/raw-line.py "$tmp/raw-line"

./nornc tests/floats.norn -o "$tmp/floats.o"
link_program "$tmp/floats.o" "$tmp/floats"
python3 tests/floats.py "$tmp/floats"

reject '/ needs a float operand. Use truncate or float' <<'NORN'
(/ 2 1)
NORN

./nornc tests/string-basics.norn -o "$tmp/string-basics.o"
link_program "$tmp/string-basics.o" "$tmp/string-basics"
python3 tests/string-basics.py "$tmp/string-basics" ./nornc ./build/norn-seed "$NORN_ARCH"

reject 'unhandled failing call. Use try or handle' <<'NORN'
(parse-integer "12")
NORN

"$NORN_CC" -arch "$NORN_ARCH" -O2 -std=c17 -DNORN_RC_DEBUG -I. -Ibuild \
    tests/string-alignment.c -o "$tmp/string-alignment"
"$tmp/string-alignment"
for offset in 0 1 2 3 4 5 6 7 released; do
    if "$tmp/string-alignment" "$offset" >"$tmp/actual" 2>"$tmp/error"; then
        echo 'invalid string was accepted' >&2
        exit 1
    fi
    grep -F 'invalid Norn string: expected a' "$tmp/error" >/dev/null
done
reject 'unhandled file operation. Use try or handle' <<'NORN'
(read-fixnum (mut (standard-input)))
NORN
reject 'use mut to read or write' <<'NORN'
(try (read-fixnum (standard-input)))
NORN

./nornc -o "$tmp/runtime-type.o" <<'NORN'
(defun add-one (x) (+ x 1))
(add-one 'norn)
NORN
link_program "$tmp/runtime-type.o" "$tmp/runtime-type"
if "$tmp/runtime-type" 2> "$tmp/error"; then
    echo "expected a runtime type error" >&2
    exit 1
fi
grep -F 'expected an integer' "$tmp/error" >/dev/null

printf '%s\n' 'LLVM bootstrap, Common Lisp forms, and shared-list checks passed.'

cat > "$tmp/typed.norn" <<'NORN'
(declaim (ftype (function (integer) boolean) even-positive-p)
         (ftype (function (integer) integer) fib))
(defun even-positive-p (x)
  (if (< x 1) nil (= x 2)))
(defun fib (n)
  (if (< n 2) n (+ (fib (- n 1)) (fib (- n 2)))))
(let* ((input (read)))
  (if (integerp input)
      (prin1 (list (even-positive-p input) (fib input)))
      (error '|expected an integer input|)))
(terpri)
NORN
./nornc "$tmp/typed.norn" > "$tmp/typed.ll"
grep -F 'define internal tailcc i64 @norn_function_0(' "$tmp/typed.ll" >/dev/null
grep -F 'define internal tailcc i64 @norn_function_1(' "$tmp/typed.ll" >/dev/null
./nornc "$tmp/typed.norn" -o "$tmp/typed.o"
link_program "$tmp/typed.o" "$tmp/typed"
printf '%s\n' 8 | "$tmp/typed" > "$tmp/actual"
printf '%s\n' '(nil 21)' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

reject 'argument type mismatch' <<'NORN'
(declaim (ftype (function (integer) integer) typed))
(defun typed (x) x)
(typed (read))
NORN
reject 'return type does not match ftype' <<'NORN'
(declaim (ftype (function (integer) boolean) typed))
(defun typed (x) x)
NORN
reject 'ftype parameter count differs from defun' <<'NORN'
(declaim (ftype (function (integer integer) integer) typed))
(defun typed (x) x)
NORN

./nornc -o "$tmp/overflow.o" <<'NORN'
(declaim (ftype (function (integer) integer) increment))
(defun increment (x) (+ x 1))
(increment 9223372036854775807)
NORN
link_program "$tmp/overflow.o" "$tmp/overflow"
if "$tmp/overflow" 2> "$tmp/error"; then
    echo "expected an overflow error from unboxed arithmetic" >&2
    exit 1
fi
grep -F 'integer overflow' "$tmp/error" >/dev/null

cat > "$tmp/unguarded.norn" <<'NORN'
(declaim (ftype (function (sexp) integer) unpack))
(defun unpack (value)
  (+ value 1))
NORN
if ./nornc "$tmp/unguarded.norn" -o "$tmp/unguarded.o" 2> "$tmp/error"; then
    echo "expected rejection of an unguarded sexp" >&2
    exit 1
fi
test ! -e "$tmp/unguarded.o"
grep -F "$tmp/unguarded.norn:2: in unpack: argument type mismatch" "$tmp/error" >/dev/null
grep -F 'guard mixed data with a predicate' "$tmp/error" >/dev/null

./nornc -o "$tmp/guarded.o" <<'NORN'
(declaim (ftype (function (sexp) integer) unpack))
(defun unpack (value)
  (if (integerp value)
      (+ value 1)
      (error '|expected an integer|)))
(prin1 (unpack (read)))
(terpri)
NORN
link_program "$tmp/guarded.o" "$tmp/guarded"
printf '%s\n' 4 | "$tmp/guarded" > "$tmp/actual"
printf '%s\n' 5 > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

./nornc -o "$tmp/initialization.o" <<'NORN'
(declaim (ftype (function (integer) integer) early late))
(defun early (x) (late x))
(early 42)
(defun late (x) x)
NORN
link_program "$tmp/initialization.o" "$tmp/initialization"
if "$tmp/initialization" 2> "$tmp/error"; then
    echo "expected the scalar call to honor definition order" >&2
    exit 1
fi
grep -F 'global used before initialization' "$tmp/error" >/dev/null

printf '%s\n' 'Typed declarations and scalar native code checks passed.'

cat > "$tmp/macros.norn" <<'NORN'
(defun add-one (x) (+ x 1))
(defun make-increment (value) `(+ ,value ,(add-one 1)))
(defmacro increment-twice (value) (make-increment value))
(defmacro with-temporary (value &body body)
  (let* ((temporary (gensym)))
    `(let* ((,temporary ,value)) (list ,temporary ,@body))))
(defmacro discard (ignored value) value)
(defmacro assert-positive (value)
  (if (< value 1) (macro-error value '|expected a positive literal|) value))
(let* ((temporary 5) (value 7))
  (prin1 (list (increment-twice value)
               (with-temporary 8 temporary value)
               (when t (discard (not-defined 0) 11))
               (unless nil (assert-positive 17))
               (cond ((+ 1 2)) (t 0))
               `(a ,value ,@'(x y) `(z ,value ,,value))
               (macroexpand '(increment-twice 4))
               (macroexpand (list 'increment-twice 6))))
  (terpri))
NORN
printf '%s\n' '(9 (8 5 7) 11 17 3 (a 7 x y (quasiquote (z (unquote value) (unquote 7)))) (+ 4 2) (+ 6 2))' > "$tmp/expected"
check_program "$tmp/macros.norn"

cat > "$tmp/macro-error.norn" <<'NORN'
(defmacro checked-column (name)
  (if (eql name 'age) name (macro-error name '|unknown column|)))
(checked-column
  agge)
NORN
if "$tmp/stage3" "$tmp/macro-error.norn" -o "$tmp/macro-error.o" 2> "$tmp/error"; then
    echo "expected macro to reject a misspelled column" >&2
    exit 1
fi
test ! -e "$tmp/macro-error.o"
grep -F "$tmp/macro-error.norn:4: unknown column" "$tmp/error" >/dev/null
grep -F 'help:' "$tmp/error" >/dev/null

reject 'unquote outside quasiquote' <<'NORN'
,invalid
NORN

printf '%s\n' 'Macro expansion and source diagnostics passed.'

printf '%s\n' '(29 17)' > "$tmp/expected"
check_program examples/pattern-matcher.norn
printf '%s\n' '((alice chicago) (carol seattle))' > "$tmp/expected"
check_program examples/query.norn

{
    cat examples/query.norn
    printf '%s\n' '(select people' '  (name ctiy))'
} > "$tmp/query-error.norn"
line=$(wc -l < "$tmp/query-error.norn" | tr -d ' ')
if ./nornc "$tmp/query-error.norn" -o "$tmp/query-error.o" 2> "$tmp/error"; then
    echo "expected the query macro to reject the misspelled column" >&2
    exit 1
fi
grep -F "$tmp/query-error.norn:$line: unknown column" "$tmp/error" >/dev/null
test ! -e "$tmp/query-error.o"

./nornc tests/tail-calls.norn -o "$tmp/tail-calls.o"
link_program "$tmp/tail-calls.o" "$tmp/tail-calls"
(ulimit -s 256; "$tmp/tail-calls") > "$tmp/actual"
printf '%s\n' '(100000000 t 42 (50000) 42 (10 48))' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"
printf '%s\n' 'Tail calls passed with a 256 KiB stack.'

./nornc tests/non-tail-stack.norn -o "$tmp/non-tail-stack.o"
link_program "$tmp/non-tail-stack.o" "$tmp/non-tail-stack"
for mode in direct mutual indirect; do
    printf '%s\n' "$mode" > "$tmp/stack-input"
    status=0
    (ulimit -s 256; "$tmp/non-tail-stack") < "$tmp/stack-input" > "$tmp/actual" 2> "$tmp/error" || status=$?
    test "$status" -eq 1
    grep -F 'call stack exhausted (non-tail recursion)' "$tmp/error" >/dev/null
done

cat > "$tmp/higher-order.norn" <<'NORN'
(declaim
  (ftype (function (integer) integer) increment)
  (ftype (function ((function (integer) integer) integer) integer) apply-one))
(defun increment (n) (+ n 1))
(defun apply-one (f n) (funcall f n))
(prin1 (apply-one #'increment 41))
(terpri)
NORN
printf '%s\n' 42 > "$tmp/expected"
check_program "$tmp/higher-order.norn"

reject 'argument type mismatch' <<'NORN'
(declaim (ftype (function (integer) integer) increment))
(defun increment (n) (+ n 1))
(let* ((f #'increment)) (funcall f 'wrong))
NORN

reject 'argument type mismatch' <<'NORN'
(declaim
  (ftype (function (boolean) boolean) invert)
  (ftype (function ((function (integer) integer) integer) integer) apply-one))
(defun invert (x) (if x nil t))
(defun apply-one (f n) (funcall f n))
(apply-one #'invert 1)
NORN

cat > "$tmp/local-types.norn" <<'NORN'
(declaim (ftype (function (integer) (function (integer) integer)) make-adder))
(defun make-adder (x)
  (lambda (y)
    (declare (type integer y))
    (+ x y)))
(prin1 (funcall (make-adder 40) 2))
(terpri)
NORN
printf '%s\n' 42 > "$tmp/expected"
check_program "$tmp/local-types.norn"

reject 'argument type mismatch' <<'NORN'
((lambda (x) (declare (type integer x)) (+ x 1)) 'wrong)
NORN

reject 'argument type mismatch' <<'NORN'
(+ (read) 1)
NORN

printf '%s\n' 'Higher-order signatures, local declarations, and mixed-data checks passed.'

reject 'assignment type does not match declaration' <<'NORN'
(declaim (ftype (function (integer) sexp) capture))
(defun capture (n)
  (let* ((read-n (lambda () (+ n 1))))
    (setq n 'wrong)
    (funcall read-n)))
NORN

reject 'captured mutable binding data has a type that can contain a closure' <<'NORN'
(declaim (ftype (function (sexp) sexp) capture))
(defun capture (data)
  (let* ((reader (lambda () data)))
    (setq data (to-sexp 1))
    (funcall reader)))
NORN

reject 'captured mutable binding callback has a type that can contain a closure' <<'NORN'
(declaim (ftype (function ((function (integer) integer)) integer) capture))
(defun capture (callback)
  (let* ((reader (lambda () (funcall callback 42))))
    (setq callback callback)
    (funcall reader)))
NORN

reject 'captured mutable binding data has a type that can contain a closure' <<'NORN'
(declaim (ftype (function ((list-of sexp)) sexp) capture))
(defun capture (data)
  (let* ((reader (lambda () (car data))))
    (setq data nil)
    (funcall reader)))
NORN

reject 'captured mutable macro binding data has type sexp' <<'NORN'
(defmacro captured-write ()
  (let* ((data '(start))
         (update (lambda () (setq data '(changed)))))
    (funcall update)
    data))
(captured-write)
NORN

cat > "$tmp/capture-shadow.norn" <<'NORN'
(let* ((data '(outer))
       (f (lambda ()
            (let* ((data '(inner)))
              (setq data '(shadow))
              data))))
  (setq data '(changed))
  (prin1 (list data (funcall f))))
(terpri)
NORN
printf '%s\n' '((changed) (shadow))' > "$tmp/expected"
check_program "$tmp/capture-shadow.norn"

printf '%s\n' '(55 ("hello") ((1 2 3)))' > "$tmp/expected"
check_program tests/typed-lists.norn
./nornc tests/typed-lists.norn > "$tmp/typed-lists.ll"
awk '
    /^define internal tailcc i64 @norn_function_[0-9]+\(/ { worker=1; count++ }
    /^}/ { worker=0 }
    worker && /call .* @nr_(box|integer|boolean|string|cons|bind|local|apply)/ { exit 1 }
    END { if (count != 4) exit 1 }
' "$tmp/typed-lists.ll"
grep -F 'call ptr @nr_word_cons' "$tmp/typed-lists.ll" >/dev/null
grep -F 'call i64 @nr_word_car' "$tmp/typed-lists.ll" >/dev/null

reject 'list element type mismatch' <<'NORN'
(declaim (ftype (function () (list-of integer)) invalid))
(defun invalid () (cons "wrong" (the (list-of integer) nil)))
NORN

printf '%s\n' '((2 3 4) ("after" "unchanged") (1 "nested" (3)))' > "$tmp/expected"
check_program tests/map.norn

printf '%s\n' '(42 42)' > "$tmp/expected"
check_program tests/typed-closure.norn
./nornc tests/typed-closure.norn > "$tmp/typed-closure.ll"
awk '
    /^define internal tailcc i64 @norn_lambda_[0-9]+\(/ { worker=1; count++ }
    /^}/ { worker=0 }
    worker && /call .* @nr_(box|integer|boolean|string|bind|local|apply)/ { exit 1 }
    END { if (count != 1) exit 1 }
' "$tmp/typed-closure.ll"
grep -F 'call { ptr, ptr } @nr_word_target' "$tmp/typed-closure.ll" >/dev/null
printf '%s\n' 'Word-representation list and closure tests passed.'

printf '%s\n' '((11 21) ("norn") ((11 21)))' > "$tmp/expected"
check_program tests/specialization.norn
./nornc tests/specialization.norn > "$tmp/specialization.ll"
awk '
    /^define internal tailcc i64 @norn_function_[0-2]\(/ { worker=1; count++ }
    /^}/ && worker { worker=0; entries++ }
    worker && /call ptr @nr_word_cons/ { constructors++ }
    worker && /call { ptr, ptr } @nr_word_target/ { typed_calls++ }
    worker && /call .* @nr_(apply|box|integer|boolean|string|bind|local|list_)/ { exit 1 }
    END { if (count != 3 || entries != 3 || constructors != 3 || typed_calls != 3) exit 1 }
' "$tmp/specialization.ll"

reject 'wrong number of type arguments' <<'NORN'
(declaim (ftype (forall (a b) (function (a) b)) generic))
(defun generic (x) x)
(specialize generic (fixnum))
NORN

cat > "$tmp/typed-effects.norn" <<'NORN'
(declaim (ftype (function (fixnum) fixnum) show-and-increment))
(defun show-and-increment (n)
  (prin1 n)
  (terpri)
  (+ n 1))
(prin1 (show-and-increment 41))
(terpri)
NORN
printf '%s\n' 41 42 > "$tmp/expected"
check_program "$tmp/typed-effects.norn"
./nornc "$tmp/typed-effects.norn" > "$tmp/typed-effects.ll"
awk '
    /^define internal tailcc i64 @norn_function_0\(/ { worker=1; count++ }
    /^}/ { worker=0 }
    worker && /call i64 @nr_print_word/ { printed++ }
    worker && /call .* @nr_(apply|box|integer)/ { exit 1 }
    END { if (count != 1 || printed != 1) exit 1 }
' "$tmp/typed-effects.ll"
printf '%s\n' 'Generic word specialization and typed effects passed.'

printf '%s\n' 83 > "$tmp/expected"
check_program tests/typed-mutation.norn
./nornc tests/typed-mutation.norn > "$tmp/typed-mutation.ll"
grep -F 'call ptr @nr_word_cell' "$tmp/typed-mutation.ll" >/dev/null
awk '
    /^define internal tailcc i64 @norn_lambda_[0-9]+\(/ { worker=1; count++ }
    /^}/ { worker=0 }
    worker && /call .* @nr_(apply|box|integer|bind|assign)/ { exit 1 }
    END { if (count != 1) exit 1 }
' "$tmp/typed-mutation.ll"
printf '%s\n' 'Typed mutable closures passed.'

./nornc tests/callback-abi.norn -o "$tmp/callback-abi.o"
link_program "$tmp/callback-abi.o" "$tmp/callback-abi"
(ulimit -s 256; "$tmp/callback-abi") > "$tmp/actual"
printf '%s\n' '(42 0 42)' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

./nornc tests/callback-abi.norn > "$tmp/callback-abi.ll"
awk '
    /^define internal tailcc i64 @norn_function_1\(/ { worker=1; count++ }
    /^}/ { worker=0 }
    worker && /musttail call tailcc i64 %/ { transfers++ }
    worker && /@nr_(apply|box|bind|local)/ { exit 1 }
    END { if (count != 1 || transfers != 1) exit 1 }
' "$tmp/callback-abi.ll"

./nornc -o "$tmp/signature-mismatch.o" <<'NORN'
(declaim (ftype (function (boolean) boolean) invert)
         (ftype (function () sexp) store)
         (ftype (function (sexp) integer) recover))
(defun invert (value) (if value nil t))
(defun store () (function-to-sexp #'invert))
(defun recover (value)
  (funcall (sexp-to-function (function (integer) integer) value) 42))
(recover (store))
NORN
link_program "$tmp/signature-mismatch.o" "$tmp/signature-mismatch"
if "$tmp/signature-mismatch" 2> "$tmp/error"; then
    echo 'expected a dynamic function signature mismatch' >&2
    exit 1
fi
grep -F 'function signature mismatch' "$tmp/error" >/dev/null
grep -F 'wrapping lambda' "$tmp/error" >/dev/null

reject 'Use a wrapping lambda' <<'NORN'
(declaim (ftype (function (boolean) boolean) invert)
         (ftype (function ((function (integer) integer)) integer) apply-one))
(defun invert (x) (if x nil t))
(defun apply-one (f) (funcall f 1))
(apply-one #'invert)
NORN

./nornc bootstrap.norn > "$tmp/whole-compiler.ll"
if grep -E '(^define .*@(norn_function|norn_lambda)_[0-9]+_(boxed|word)|call .*@nr_apply)' "$tmp/whole-compiler.ll" >/dev/null; then
    echo 'found a second native entry or an ABI conversion call in the compiler' >&2
    exit 1
fi
printf '%s\n' 'Exact callback signatures and 100 million indirect tail calls passed.'

./nornc tests/checked-list.norn -o "$tmp/checked-list.o"
link_program "$tmp/checked-list.o" "$tmp/checked-list"
printf '%s\n' '(4 -2)' nil '((1 2) nil (3))' | "$tmp/checked-list" > "$tmp/actual"
printf '%s\n' '((4 -2) 4 nil)' '((1 2) nil (3))' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

if printf '%s\n' '(4 "wrong")' nil nil | "$tmp/checked-list" 2> "$tmp/error"; then
    echo 'expected checked-list to reject a malformed element' >&2
    exit 1
fi
grep -F 'element [2]: expected a fixnum' "$tmp/error" >/dev/null

if printf '%s\n' '(4)' nil '((1) ("wrong"))' | "$tmp/checked-list" > /dev/null 2> "$tmp/error"; then
    echo 'expected checked-list to reject a malformed nested element' >&2
    exit 1
fi
grep -F 'element [2][1]: expected a fixnum' "$tmp/error" >/dev/null

cat > "$tmp/shared-typed-tail.norn" <<'NORN'
(let* ((tail (list 2 3))
       (mixed (cons (to-sexp 1) (sexp-list-view (to-sexp tail)))))
  (prin1 (checked-list (list-of fixnum) (to-sexp mixed)))
  (terpri))
NORN
printf '%s\n' '(1 2 3)' > "$tmp/expected"
check_program "$tmp/shared-typed-tail.norn"

./nornc tests/shared-list-random.norn -o "$tmp/shared-list-random.o"
link_program "$tmp/shared-list-random.o" "$tmp/shared-list-random"
python3 tests/shared-list-random.py "$tmp/shared-list-random"

reject 'return type does not match ftype' <<'NORN'
(declaim (ftype (function (sexp) fixnum) unchecked))
(defun unchecked (value) (if (consp value) (car value) 0))
NORN
printf '%s\n' 'Explicit checked-list copies and mixed-list views passed.'

./nornc tests/rest-parameters.norn -o "$tmp/rest.o"
link_program "$tmp/rest.o" "$tmp/rest"
(ulimit -s 256; "$tmp/rest") > "$tmp/actual"
printf '%s\n' 86 42 > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"
printf '%s\n' 'Rest arguments, apply, and indirect rest tail calls passed.'

reject 'asserted type does not match expression' <<'NORN'
(declaim (ftype (function (&rest fixnum) fixnum) rest-int))
(defun rest-int (&rest items) (if (null items) 0 (car items)))
(rest-int 'wrong)
NORN

cat > "$tmp/abi-batch.norn" <<'NORN'
(declaim (ftype (function () fixnum) wrong-first wrong-second raw-result))
(defun wrong-first () 'first)
(defun wrong-second () "second")
(defun raw-result () 42)
(defun wrong-tail () (raw-result))
NORN
if NORN_ABI_AUDIT=1 ./nornc "$tmp/abi-batch.norn" > /dev/null 2> "$tmp/abi-batch.log"; then
    echo "ABI audit accepted mismatched signatures" >&2
    exit 1
fi
grep -F 'in wrong-first: expected integer, actual symbol' "$tmp/abi-batch.log" >/dev/null
grep -F 'in wrong-second: expected integer, actual string' "$tmp/abi-batch.log" >/dev/null
grep -F 'in wrong-tail: raw-result: expected sexp, actual integer' "$tmp/abi-batch.log" >/dev/null
grep -Eq '^ABI mismatches: [2-9][0-9]*$' "$tmp/abi-batch.log"

./nornc tests/sexp-widening.norn -o "$tmp/sexp-widening.o"
link_program "$tmp/sexp-widening.o" "$tmp/sexp-widening"
(ulimit -s 256; "$tmp/sexp-widening") > "$tmp/actual"
printf '%s\n' '42' '(1 2)' '(1 a nil)' '9' '(1 t a "s" nil)' '(3 4)' '(5 b)' '(c)' '(7 8)' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

reject 'argument cannot widen to sexp' <<'NORN'
(declaim (ftype (function (sexp) sexp) keep)
         (ftype (function () sexp) bad))
(defun keep (x) x)
(defun bad () (keep (list 1 2)))
NORN

reject 'argument type mismatch' <<'NORN'
(declaim (ftype (function (fixnum) fixnum) keep-int)
         (ftype (function (sexp) fixnum) bad))
(defun keep-int (x) x)
(defun bad (x) (keep-int x))
NORN

reject 'return type does not match ftype' <<'NORN'
(declaim (ftype (function () fixnum) count)
         (ftype (function () sexp) bad))
(defun count () 1)
(defun bad () (count))
NORN

./nornc -o "$tmp/mixed-element.o" <<'NORN'
(declaim (ftype (function () (list-of fixnum)) bad-list))
(defun bad-list () (checked-list (list-of fixnum) (to-sexp (list 1 'a nil))))
(to-sexp (bad-list))
NORN
link_program "$tmp/mixed-element.o" "$tmp/mixed-element"
if "$tmp/mixed-element" 2> "$tmp/error"; then
    echo 'expected a checked conversion to reject the mixed list' >&2
    exit 1
fi
grep -F 'element [2]: expected a fixnum' "$tmp/error" >/dev/null
printf '%s\n' 'S-expression widening, typed list inference, and widening before tail calls passed.'

reject 'Add a function type declaration' <<'NORN'
(let* ((f #'list))
  (funcall f))
NORN

reject 'Add a function type declaration' <<'NORN'
(funcall #'list)
NORN

# A function's own entry proves its definition was installed. The early/late
# fixture above exercises the remaining guard across a call to another function.
./nornc benchmarks/fib.norn > "$tmp/fib.ll"
awk '
    /^define internal tailcc i64 @norn_function_0\(/ { body=1; seen++ }
    /^}/ { body=0 }
    body && /load i1, ptr @norn_defined_0/ { bad=1 }
    body && /call tailcc i64 @norn_function_0/ { calls++ }
    END { if (seen != 1 || calls != 2 || bad) exit 1 }
' "$tmp/fib.ll"

./nornc benchmarks/list.norn > "$tmp/list-benchmark.ll"
awk '
    /^define internal tailcc i64 @norn_function_1\(/ { body=1; seen++ }
    /^}/ { body=0 }
    body && /call i64 @nr_word_car/ { word++ }
    body && /call .* @nr_(list_car|is_integer|unbox_integer|primitive_)/ { bad=1 }
    END { if (seen != 1 || word != 1 || bad) exit 1 }
' "$tmp/list-benchmark.ll"

"$NORN_CC" -arch "$NORN_ARCH" -O2 -std=c17 -DNORN_RC_DEBUG -I. -Ibuild tests/integer-boxes.c -o "$tmp/integer-boxes"
"$tmp/integer-boxes" > "$tmp/actual"
printf '%s\n' -4611686018427387904 4611686018427387903 -4611686018427387905 \
    4611686018427387904 -9223372036854775808 9223372036854775807 > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"
for violation in double-release stale-read; do
    if "$tmp/integer-boxes" "$violation" 2> "$tmp/error"; then
        echo "expected the integer-box debug check to fail" >&2
        exit 1
    fi
    grep -F 'released integer box' "$tmp/error" >/dev/null
done

./nornc tests/integer-boxes.norn -o "$tmp/integer-program.o"
"$NORN_CC" -arch "$NORN_ARCH" -O2 -std=c17 -DNORN_RC_DEBUG -Ibuild -c native_runtime.c -o "$tmp/debug-runtime.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/integer-program.o" "$tmp/debug-runtime.o" -o "$tmp/integer-program"
"$tmp/integer-program" > "$tmp/actual"
cmp "$tmp/expected" "$tmp/actual"

./nornc tests/borrowed-stress.norn -o "$tmp/borrowed-stress.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/borrowed-stress.o" "$tmp/debug-runtime.o" -o "$tmp/borrowed-stress"
(ulimit -s 256; "$tmp/borrowed-stress") > "$tmp/actual"
cmp tests/borrowed-stress.expected "$tmp/actual"

./nornc tests/typed-list-rc.norn -o "$tmp/typed-list-rc.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/typed-list-rc.o" "$tmp/debug-runtime.o" -o "$tmp/typed-list-rc"
for mode in 1 2 4; do
    printf '%s\n' "$mode" | (ulimit -s 256; "$tmp/typed-list-rc") > "$tmp/actual"
    printf '%s\n' 1 > "$tmp/expected"
    cmp "$tmp/expected" "$tmp/actual"
done

./nornc tests/closure-rc.norn -o "$tmp/closure-rc.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/closure-rc.o" "$tmp/debug-runtime.o" -o "$tmp/closure-rc"
"$tmp/closure-rc" > "$tmp/actual"
printf '%s\n' 9223372036854775807 > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

./nornc tests/string-rc.norn -o "$tmp/string-rc.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/string-rc.o" "$tmp/debug-runtime.o" -o "$tmp/string-rc"
printf '%s\n' '"dynamic"' '("shared" "shared")' '"before"' | "$tmp/string-rc" > "$tmp/actual"
printf '%s\n' t t t > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

./nornc tests/macro-rc.norn > "$tmp/macro-rc.ll"
grep -E '^@norn_quote_pair_.*private constant' "$tmp/macro-rc.ll" >/dev/null
grep -E '^@norn_static_closure_.*private constant' "$tmp/macro-rc.ll" >/dev/null
if grep -F 'call ptr @nr_cons' "$tmp/macro-rc.ll" >/dev/null; then
    echo 'quoted code should use static objects' >&2
    exit 1
fi
./nornc tests/macro-rc.norn -o "$tmp/macro-rc.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/macro-rc.o" "$tmp/debug-runtime.o" -o "$tmp/macro-rc"
"$tmp/macro-rc" > "$tmp/actual"
printf '%s\n' '(9223372036854775807 "macro")' '(quote (-9223372036854775808 "macro"))' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

"$NORN_CC" -arch "$NORN_ARCH" -O2 -std=c17 -I. -Ibuild tests/list-reuse.c -o "$tmp/list-reuse"
"$tmp/list-reuse"

reject 'local function calls must be direct and in tail position' <<'NORN'
(labels ((step (n) (if (= n 0) 0 (+ 1 (step (- n 1))))))
  (step 3))
NORN

reject 'enter the local function with a direct tail call' <<'NORN'
(labels ((step (n) n))
  #'step)
NORN

./nornc tests/jump-loops.norn > "$tmp/jump-loops.ll"
if grep -E 'call .*@(nr_word_closure|nr_word_target)' "$tmp/jump-loops.ll"; then
    echo 'loop allocated or called a closure' >&2
    exit 1
fi
./nornc tests/jump-loops.norn -o "$tmp/jump-loops.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/jump-loops.o" "$tmp/debug-runtime.o" -o "$tmp/jump-loops"
(ulimit -s 256; "$tmp/jump-loops") > "$tmp/actual"
printf '%s\n' '(done 2 1 0 "c" b a)' 1000000 4 8 6 0 6 t nil > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

. tests/array-rejections.sh
./nornc tests/owned-arrays.norn -o "$tmp/owned-arrays.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/owned-arrays.o" "$tmp/debug-runtime.o" -o "$tmp/owned-arrays"
printf '%s\n' '"dynamic"' | "$tmp/owned-arrays" > "$tmp/actual"
printf '%s\n' 10 9 '"dynamic"' -9223372036854775808 9 5 100000 > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"

./nornc tests/array-bounds.norn -o "$tmp/array-bounds.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/array-bounds.o" "$tmp/debug-runtime.o" -o "$tmp/array-bounds"
for mode in 1 2 3; do
    for index in -1 2; do
        status=0
        printf '%s\n' "$mode" "$index" | "$tmp/array-bounds" > "$tmp/actual" 2> "$tmp/error" || status=$?
        test "$status" = 1
        test ! -s "$tmp/actual"
        grep -F 'array index out of bounds' "$tmp/error" >/dev/null
    done
done
printf '%s\n' 'Owned arrays, borrowing, bounds and cleanup passed.'

./nornc tests/f64-gemm.norn -o "$tmp/f64-gemm.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/f64-gemm.o" "$tmp/debug-runtime.o" -o "$tmp/f64-gemm"
env -u NORN_DISABLE_ACCELERATE "$tmp/f64-gemm" > "$tmp/actual"
printf '%s\n' '(t 12.0 12.0 2.0)' '(t 0.0 0.0)' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"
NORN_DISABLE_ACCELERATE=1 "$tmp/f64-gemm" > "$tmp/actual"
printf '%s\n' '(nil 99.0 99.0 2.0)' '(t 0.0 0.0)' > "$tmp/expected"
cmp "$tmp/expected" "$tmp/actual"
cat > "$tmp/invalid-gemm.norn" <<'NORN'
(let* ((a (make-array 1 :element-type 'float))
       (out (make-array 1 :element-type 'float)))
  (%try-f64-gemm a a (mut out) 2 1 1))
NORN
./nornc "$tmp/invalid-gemm.norn" -o "$tmp/invalid-gemm.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/invalid-gemm.o" "$tmp/debug-runtime.o" -o "$tmp/invalid-gemm"
status=0
"$tmp/invalid-gemm" > "$tmp/actual" 2> "$tmp/error" || status=$?
test "$status" = 1
grep -F 'invalid float matrix buffers for matrix multiplication' "$tmp/error" >/dev/null
printf '%s\n' 'Checked float matrix multiplication and disabled-backend status passed.'

. tests/aggregate-rejections.sh
./nornc tests/aggregates.norn -o "$tmp/aggregates.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/aggregates.o" "$tmp/debug-runtime.o" -o "$tmp/aggregates"
(ulimit -s 256; "$tmp/aggregates") > "$tmp/actual"
cmp tests/aggregates.expected "$tmp/actual"
cat > "$tmp/checked-record.norn" <<'NORN'
(prin1 (checked-record (option fixnum) (to-sexp (make-some (string) "wrong"))))
NORN
./nornc "$tmp/checked-record.norn" -o "$tmp/checked-record.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/checked-record.o" "$tmp/debug-runtime.o" -o "$tmp/checked-record"
status=0
"$tmp/checked-record" > "$tmp/actual" 2> "$tmp/error" || status=$?
test "$status" = 1
grep -F 'record type does not match' "$tmp/error" >/dev/null
printf '%s\n' 'Structs, unions, pattern coverage, tail calls and cleanup passed.'

. tests/effect-rejections.sh
"$NORN_CC" -arch "$NORN_ARCH" -O2 -std=c17 -DNORN_RC_DEBUG -I. -Ibuild \
    tests/file-close-error.c -o "$tmp/file-close-error"
"$tmp/file-close-error"
./nornc tests/effects.norn -o "$tmp/effects.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/effects.o" "$tmp/debug-runtime.o" -o "$tmp/effects"
printf 'standard I/O\n' | (ulimit -s 256; ulimit -n 32; "$tmp/effects" "$tmp/io.txt") > "$tmp/actual"
cmp tests/effects.expected "$tmp/actual"

cat > "$tmp/unhandled-effect.norn" <<'NORN'
(defunion demo-error (bad-record (number fixnum)))
(declaim (ftype (function () fixnum :fails demo-error) bad))
(defun bad () (fail (make-bad-record 17)))
(try (bad))
NORN
./nornc "$tmp/unhandled-effect.norn" -o "$tmp/unhandled-effect.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/unhandled-effect.o" "$tmp/debug-runtime.o" -o "$tmp/unhandled-effect"
status=0
"$tmp/unhandled-effect" > "$tmp/actual" 2> "$tmp/error" || status=$?
test "$status" = 1
grep -F 'unhandled-effect.norn:3: unhandled error (demo-error bad-record :number 17)' "$tmp/error" >/dev/null
printf '%s\n' 'Typed failures, tail try, file I/O and resource cleanup passed.'
