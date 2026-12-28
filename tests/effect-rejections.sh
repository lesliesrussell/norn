# Sourced by check.sh after defining reject.
reject 'unhandled failing call. Use try or handle' <<'NORN'
(defunion problem (bad))
(declaim (ftype (function () fixnum :fails problem) f))
(defun f () 1)
(f)
NORN

reject 'fail needs a function declared with :fails' <<'NORN'
(defunion problem (bad))
(declaim (ftype (function () fixnum) f))
(defun f () (fail (make-bad)))
NORN

reject 'fail value has the wrong error union' <<'NORN'
(defunion problem (bad))
(defunion other-problem (other-bad))
(declaim (ftype (function () fixnum :fails problem) f))
(defun f () (fail (make-other-bad)))
NORN

reject 'cannot propagate this error. Declare :fails or convert it with handle' <<'NORN'
(defunion problem (bad))
(defunion ambiguous (one (error problem)) (two (error problem)))
(declaim (ftype (function () fixnum :fails problem) f)
         (ftype (function () fixnum :fails ambiguous) g))
(defun f () 1)
(defun g () (try (f)))
NORN

reject 'try or handle needs a call declared with :fails' <<'NORN'
(declaim (ftype (function () fixnum) f))
(defun f () 1)
(try (f))
NORN

reject 'nonexhaustive match. Add a default or cover: timeout' <<'NORN'
(defunion problem (bad) (timeout))
(declaim (ftype (function () fixnum :fails problem) f))
(defun f () (fail (make-bad)))
(handle (f) ((bad) 0))
NORN

reject 'unhandled file operation. Use try or handle' <<'NORN'
(open "missing")
NORN

reject 'use mut to read or write' <<'NORN'
(declaim (ftype (function (file) string :fails io-error) f))
(defun f (input) (try (read input)))
NORN

reject 'cannot move or return a borrowed file' <<'NORN'
(declaim (ftype (function (file) file) f))
(defun f (input) input)
NORN

reject 'tail call cannot borrow a local file' <<'NORN'
(declaim (ftype (function ((mut file)) string :fails io-error) forward)
         (ftype (function (string) string :fails io-error) bad))
(defun forward ((mut input)) (try (read (mut input))))
(defun bad (path)
  (let* ((input (try (open path))))
    (try (forward (mut input)))))
NORN

reject 'use after move of file' <<'NORN'
(declaim (ftype (function (string) string :fails io-error) bad))
(defun bad (path)
  (let* ((input (try (open path))))
    (try (close (move input)))
    (try (read (mut input)))))
NORN

reject 'unhandled failing call. Use try or handle' <<'NORN'
(defunion problem (bad))
(declaim (ftype (function ((function () fixnum :fails problem)) fixnum) bad-call))
(defun bad-call (callback) (funcall callback))
NORN

reject 'unhandled failing call. Use try or handle' <<'NORN'
(defunion problem (bad))
(declaim (ftype (function (&rest fixnum) fixnum :fails problem) f))
(defun f (&rest values) (fail (make-bad)))
(apply #'f (list 1))
NORN
