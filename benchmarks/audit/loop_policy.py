"""Compare native arm64 loop-policy timings and Norn object sizes."""
import argparse
import os
from pathlib import Path
import statistics
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
AUDIT = Path(__file__).resolve().parent

PREPARE = "define void @prepare() { call void @norn_entry(ptr null) ret void }\n"
LIST_ADAPTER = """
define ptr @build(i64 %size) {
  %word = call tailcc i64 @norn_function_0(ptr null, i64 %size, i64 0)
  %head = inttoptr i64 %word to ptr
  ret ptr %head
}
define i64 @sum(ptr %head) {
  %word = ptrtoint ptr %head to i64
  %total = call tailcc i64 @norn_function_1(ptr null, i64 %word, i64 0)
  ret i64 %total
}
"""
SCALAR_ADAPTER = """
define i64 @compute(i64 %input) {
  %answer = call tailcc i64 @norn_function_{slot}(ptr null)
  %value = inttoptr i64 %answer to ptr
  %result = call i64 @nr_unbox_integer(ptr %value)
  call void @nr_sexp_release(ptr %value)
  ret i64 %result
}
"""
MIXED_WRAPPER = """
(declaim (type sexp *items*)
         (ftype (function (fixnum sexp) sexp) input-items)
         (ftype (function () sexp) run-kernel))
(defun input-items (n items)
  (if (= n 0) items
      (input-items (- n 1)
        (to-sexp (cons (to-sexp n) (sexp-list-view items))))))
(defparameter *items* (input-items 10000 nil))
(defun run-kernel ()
  (if (eql (car (sexp-list-view (collect-with-loops *items*))) (to-sexp 'done)) (to-sexp 1) (to-sexp 0)))
#'run-kernel
"""


def definitions(path, marker):
    return (ROOT / path).read_text().split(marker, 1)[0]


def workloads():
    yield ("list", definitions("benchmarks/list.norn", "\n(let* ((input (read)))")
           + "\n#'build-list\n#'sum-list\n", LIST_ADAPTER, 10000, 50005000)
    yield ("mixed loop", definitions("tests/jump-loops.norn", "\n(prin1")
           + MIXED_WRAPPER, SCALAR_ADAPTER.replace("{slot}", "3"), 1, 1)
    for fixture, name, expected in (("pattern-matcher", "pattern matcher", "(29 17)"),
                                    ("query", "query DSL", "((alice chicago) (carol seattle))")):
        yield name, (ROOT / "examples" / f"{fixture}.norn").read_text(), None, None, expected


def build(compiler_dir, source, adapter, driver, output, cc, expected):
    ir = subprocess.check_output([compiler_dir / "nornc", source], text=True)
    ll = output.with_suffix(".ll")
    ll.write_text(ir if adapter is None else ir + "\n" + PREPARE + adapter)
    obj = output.with_suffix(".o")
    subprocess.run([*cc, "-Wno-override-module", "-x", "ir", "-c", ll, "-o", obj], check=True)
    runtime = output.with_name(output.name + "-runtime.c")
    runtime.write_text('#define main norn_unused_main\n#include "native_runtime.c"\n')
    if adapter is None:
        check = output.with_name(output.name + "-check")
        subprocess.run([*cc, "-Wl,-dead_strip", obj, ROOT / "build/norn-runtime.o", "-o", check],
                       check=True)
        if subprocess.check_output([check], text=True).strip() != expected:
            raise RuntimeError(f"{source} returned an unexpected result")
    options = ["-DLOOP_POLICY_DSL"] if adapter is None else []
    subprocess.run([*cc, *options, "-std=c17", "-I", ROOT, "-I", ROOT / "build", runtime,
                    obj, driver, "-Wl,-dead_strip", "-o", output], check=True)
    return obj.stat().st_size


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path, help="directory containing the baseline nornc")
    parser.add_argument("--candidate", type=Path, default=ROOT, help="directory containing the new nornc")
    parser.add_argument("--samples", type=int, default=10)
    args = parser.parse_args()
    if args.samples < 1:
        parser.error("--samples must be positive")
    cc = [os.environ.get("CC", "cc"), "-arch", "arm64", "-O3"]
    print("| Workload | Before µs | Before object bytes | After µs | After object bytes | Change |",
          flush=True)
    print("| --- | ---: | ---: | ---: | ---: | ---: |", flush=True)
    with tempfile.TemporaryDirectory(prefix="norn-loop-policy-") as tmp:
        for name, text, adapter, n, expected in workloads():
            path = Path(tmp)
            source = path / "kernel.norn"
            source.write_text(text)
            driver = AUDIT / ("driver.c" if name == "mixed loop" else "loop-policy-driver.c")
            binaries = [path / "before", path / "after"]
            sizes = [build(root, source, adapter, driver, binary, cc, expected)
                     for root, binary in zip((args.baseline.resolve(), args.candidate.resolve()), binaries)]
            samples = [[], []]
            for i in range(args.samples):
                for index in ((0, 1) if i % 2 == 0 else (1, 0)):
                    operands = [] if n is None else [str(n), str(expected)]
                    output = subprocess.check_output([binaries[index], *operands], text=True)
                    elapsed, _, *times = map(float, output.split())
                    if elapsed < 1.0:
                        raise RuntimeError(f"{name} ran for less than a second")
                    samples[index].append(times)
            phases = ("list build", "list sum (consuming)", "list free") if name == "list" else (name,)
            medians = [list(map(statistics.median, zip(*rows))) for rows in samples]
            for phase, before, after in zip(phases, *medians):
                print(f"| {phase} | {before:.4f} | {sizes[0]:,} | {after:.4f} | {sizes[1]:,} "
                      f"| {(after / before - 1) * 100:+.2f}% |", flush=True)


if __name__ == "__main__":
    main()
