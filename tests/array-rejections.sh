# Sourced by check.sh after defining reject.
reject 'use after move of array' <<'NORN'
(declaim (ftype (function () fixnum) bad))
(defun bad ()
  (let* ((original (make-array 1 :element-type 'fixnum))
         (owner original))
    (length original)))
NORN

reject 'cannot write through a read-only array borrow' <<'NORN'
(declaim (ftype (function ((array-of fixnum)) fixnum) bad))
(defun bad (a) (setf (aref a 0) 1))
NORN

reject 'cannot move or return a borrowed array' <<'NORN'
(declaim (ftype (function ((array-of fixnum)) (array-of fixnum)) bad))
(defun bad (a) a)
NORN

reject 'cannot move or return a borrowed array' <<'NORN'
(declaim (ftype (function ((array-of fixnum)) fixnum) bad))
(defun bad (a) (let* ((alias a)) (length alias)))
NORN

reject 'cannot capture an array' <<'NORN'
(declaim (ftype (function ((array-of fixnum)) (function () fixnum)) bad))
(defun bad (a) (lambda () (aref a 0)))
NORN

reject 'array owner is already mutably borrowed' <<'NORN'
(declaim (ftype (function ((mut (array-of fixnum)) fixnum) fixnum) sink)
         (ftype (function ((mut (array-of fixnum))) fixnum) bad))
(defun sink ((mut a) x) (setf (aref a 0) x))
(defun bad ((mut a)) (sink (mut a) (aref a 0)))
NORN

reject 'cannot mutably borrow an array already borrowed' <<'NORN'
(declaim (ftype (function ((array-of fixnum) (mut (array-of fixnum))) fixnum) sink)
         (ftype (function ((mut (array-of fixnum))) fixnum) bad))
(defun sink (a (mut b)) (setf (aref b 0) (aref a 0)))
(defun bad ((mut a)) (sink a (mut a)))
NORN

reject 'cannot move an array already borrowed' <<'NORN'
(declaim (ftype (function ((array-of fixnum) (move (array-of fixnum))) fixnum) sink)
         (ftype (function ((move (array-of fixnum))) fixnum) bad))
(defun sink (a (move b)) (+ (length a) (length b)))
(defun bad ((move a)) (let* ((answer (sink a (move a)))) (+ answer 1)))
NORN

reject 'cannot move or return a borrowed array' <<'NORN'
(declaim (ftype (function ((move (array-of fixnum))) fixnum) sink)
         (ftype (function ((array-of fixnum)) fixnum) bad))
(defun sink ((move a)) (length a))
(defun bad (a) (sink (move a)))
NORN

reject 'array argument requires mut or move' <<'NORN'
(declaim (ftype (function ((mut (array-of fixnum))) fixnum) sink)
         (ftype (function ((mut (array-of fixnum))) fixnum) bad))
(defun sink ((mut a)) (setf (aref a 0) 1))
(defun bad ((mut a)) (sink a))
NORN

reject 'array argument requires mut or move' <<'NORN'
(declaim (ftype (function ((move (array-of fixnum))) fixnum) sink)
         (ftype (function ((move (array-of fixnum))) fixnum) bad))
(defun sink ((move a)) (length a))
(defun bad ((move a)) (sink a))
NORN

reject 'tail call cannot borrow a local array' <<'NORN'
(declaim (ftype (function ((array-of fixnum)) fixnum) sink)
         (ftype (function () fixnum) bad))
(defun sink (a) (length a))
(defun bad () (let* ((a (make-array 1 :element-type 'fixnum))) (sink a)))
NORN

reject 'cannot store an array in sexp' <<'NORN'
(declaim (ftype (function () sexp) bad))
(defun bad () (to-sexp (make-array 1 :element-type 'fixnum)))
NORN

reject 'cannot store an array in a list' <<'NORN'
(declaim (ftype (function () (list-of sexp)) bad))
(defun bad () (list (make-array 1 :element-type 'fixnum)))
NORN

reject 'unknown return type in ftype' <<'NORN'
(declaim (ftype (function () (array-of (array-of fixnum))) bad))
(defun bad () nil)
NORN

reject 'array element type mismatch' <<'NORN'
(declaim (ftype (function ((mut (array-of fixnum))) fixnum) bad))
(defun bad ((mut a)) (setf (aref a 0) "wrong"))
NORN

reject 'cannot move an outer array across a loop iteration' <<'NORN'
(declaim (ftype (function ((move (array-of fixnum))) fixnum) consume)
         (ftype (function () fixnum) bad))
(defun consume ((move a)) (length a))
(defun bad ()
  (let* ((a (make-array 1 :element-type 'fixnum)))
    (dotimes (i 2) (consume (move a)))
    0))
NORN

reject 'cannot move an array already borrowed' <<'NORN'
(declaim (ftype (function ((move (array-of fixnum))) fixnum) consume)
         (ftype (function () fixnum) bad))
(defun consume ((move a)) (length a))
(defun bad ()
  (let* ((a (make-array 1 :element-type 'fixnum)))
    (setf (aref a 0) (consume (move a)))))
NORN

reject 'argument type mismatch. Use a wrapping lambda' <<'NORN'
(declaim (ftype (function ((function ((array-of fixnum)) fixnum)) fixnum) use-reader)
         (ftype (function ((mut (array-of fixnum))) fixnum) writer)
         (ftype (function () fixnum) bad))
(defun use-reader (reader) 0)
(defun writer ((mut a)) (setf (aref a 0) 1))
(defun bad () (use-reader #'writer))
NORN

reject 'array return needs an exact function type' <<'NORN'
(defun bad () (make-array 1 :element-type 'fixnum))
NORN

reject 'branches with an array result need the same array type' <<'NORN'
(declaim (ftype (function (boolean) sexp) bad))
(defun bad (condition)
  (if condition (make-array 1 :element-type 'fixnum) (to-sexp 0)))
NORN

reject 'argument type mismatch' <<'NORN'
(let* ((input (make-array 1 :element-type 'fixnum))
       (out (make-array 1 :element-type 'float)))
  (%try-f64-gemm input input (mut out) 1 1 1))
NORN

reject 'array argument requires mut or move' <<'NORN'
(let* ((input (make-array 1 :element-type 'float))
       (out (make-array 1 :element-type 'float)))
  (%try-f64-gemm input input out 1 1 1))
NORN

reject 'cannot mutably borrow an array already borrowed' <<'NORN'
(let* ((input (make-array 1 :element-type 'float)))
  (%try-f64-gemm input input (mut input) 1 1 1))
NORN
