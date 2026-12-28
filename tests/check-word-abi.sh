#!/bin/sh
# Necessary Part A gate: every declared concrete function in the compiler
# must lower with its declared words before the compatibility ABI can go.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$root"
export NORN_CC="${NORN_CC:-${CC:-cc}}"
export NORN_ARCH="${NORN_ARCH:-$(uname -m)}"

sed '$d' bootstrap.norn > "$tmp/audit.norn"
cat >> "$tmp/audit.norn" <<'NORN'

(defun concrete-abi-parameter-p (types)
  (when types
    (or (null (eql (checked-car types) 'sexp))
        (concrete-abi-parameter-p (checked-cdr types)))))

(defun require-concrete-compiler-entries (forms globals)
  (when forms
    (let* ((form (checked-car forms)))
      (when (eql (definition-kind form) 'defun)
        (let* ((name (cadr form))
               (signature (declared-ftype name globals)))
          (when (and signature
                     (or (null (eql (caddr signature) 'sexp))
                         (concrete-abi-parameter-p (cadr signature)))
                     (null (memberp name *scalar-functions*)))
            (source-context form)
            (error '|declared concrete function still uses the sexp ABI|))))
      (require-concrete-compiler-entries (checked-cdr forms) globals))))

(defun audit-compiler-abi (forms)
  (let* ((bindings (collect-globals forms (list nil nil) 0))
         (ftypes (collect-ftypes forms nil bindings))
         (globals (list (checked-car bindings) (cadr bindings) nil ftypes)))
    (setq *declared-global-types* (collect-global-types forms bindings nil))
    (setq *scalar-functions* (scalar-candidates forms globals))
    (scalar-select forms globals)
    (require-concrete-compiler-entries forms globals)))

(audit-compiler-abi (specialize-program (aggregate-index (expand-program (read-program nil)))))
NORN

./nornc "$tmp/audit.norn" -o "$tmp/audit.o"
"$NORN_CC" -arch "$NORN_ARCH" "$tmp/audit.o" build/norn-runtime.o -o "$tmp/audit"
"$tmp/audit" < bootstrap.norn > /dev/null

if grep -En 'apply_from_sexp|nr_apply\(|arity == SIZE_MAX|\.arity = SIZE_MAX' native_runtime.c norn_runtime.h macro_runtime.h; then
    echo 'conversion dispatch or variadic list dispatch returned to the native runtime' >&2
    exit 1
fi
NORN_ABI_AUDIT=1 ./nornc bootstrap.norn > /dev/null
