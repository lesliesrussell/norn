# Sourced by check.sh after defining reject.
reject 'owned arrays cannot be aggregate fields' <<'NORN'
(defstruct bad (storage (array-of fixnum)))
NORN

reject 'argument type mismatch' <<'NORN'
(defstruct point (x fixnum))
(make-point "not a fixnum")
NORN

reject 'field reader needs its declared aggregate type' <<'NORN'
(defstruct point (x fixnum))
(defstruct other (x fixnum))
(point-x (make-other 4))
NORN

reject 'unknown copy field' <<'NORN'
(defstruct point (x fixnum))
(copy-point (make-point 3) :xx 4)
NORN

reject 'copy field type mismatch' <<'NORN'
(defstruct point (x fixnum))
(copy-point (make-point 3) :x "bad")
NORN

reject 'nonexhaustive match. Add a default or cover: rect' <<'NORN'
(defunion shape (circle (r fixnum)) (rect (w fixnum) (h fixnum)))
(declaim (ftype (function (shape) fixnum) area))
(defun area (s) (match s ((circle _) 0)))
NORN

reject 'nonexhaustive match. Add a default or cover: circle' <<'NORN'
(defunion shape (circle (r fixnum)) (rect (w fixnum) (h fixnum)))
(declaim (ftype (function (shape) fixnum) area))
(defun area (s)
  (match s ((circle (var r)) :when (< 0 r) r) ((rect _ _) 1)))
NORN

reject 'unknown union case in match' <<'NORN'
(defunion shape (circle (r fixnum)) (rect (w fixnum) (h fixnum)))
(declaim (ftype (function (shape) fixnum) area))
(defun area (s) (match s ((triangle _) 0) (_ 42)))
NORN

reject 'pattern has the wrong number of fields' <<'NORN'
(defunion shape (circle (r fixnum)))
(declaim (ftype (function (shape) fixnum) area))
(defun area (s) (match s ((circle _ _) 0)))
NORN

reject 'argument type mismatch' <<'NORN'
(declaim (ftype (function ((option fixnum)) fixnum) read-option))
(defun read-option (value) (match value ((some (var n)) n) ((none) 0)))
(read-option (make-some (string) "bad"))
NORN

reject 'nonexhaustive match. Add a default or cover: circle rect' <<'NORN'
(defunion shape (circle (r fixnum)) (rect (w fixnum) (h fixnum)))
(declaim (ftype (function (shape) fixnum) area))
(defun area (s) (match s (_ :when nil 0)))
NORN

reject 'cannot infer constructor type arguments. Supply a type list' <<'NORN'
(make-none)
NORN

reject 'conflicting constructor field types' <<'NORN'
(defstruct (bundle element) (first element) (second element))
(make-bundle 1 "mixed")
NORN
