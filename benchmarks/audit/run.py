import argparse
import os
from pathlib import Path
import statistics
import subprocess
import tempfile

SOURCE = Path(__file__).resolve().parent
ROOT = SOURCE.parents[1]
OUT = ROOT / "build/benchmark-audit-llvm"
OUT.mkdir(parents=True, exist_ok=True)
CASES = {"fib": (25, 75025), "arithmetic": (100000, 625017),
         "list": (10000, 50005000)}
# The native adapters appended below call these entries directly.
ENTRY_POINTS = {"fib": ("fib",), "arithmetic": ("arithmetic",),
                "list": ("build-list", "sum-list")}
CC = os.environ.get("CC", "cc")
CFLAGS = ("-std=c17", "-O3", "-Wall", "-Wextra", "-Werror")

def command(*args):
    print("+", " ".join(map(str, args)), flush=True)
    subprocess.run(args, check=True, env={**os.environ, "NORN_CC": CC})

def build():
    arch = (CC, "-arch", "arm64")
    runtime_source = OUT / "llvm-runtime.c"
    runtime_source.write_text(
        '#define main norn_unused_main\n#include "native_runtime.c"\n'
        '#undef main\nvoid cleanup(void) {}\n'
    )
    runtime = OUT / "llvm-runtime.o"
    command(*arch, *CFLAGS, "-I.", "-Ibuild", "-c", runtime_source, "-o", runtime)
    for name in CASES:
        source = ROOT / f"benchmarks/{name}.norn"
        kernel = OUT / f"{name}-kernels.norn"
        text = source.read_text()
        definitions = text[:text.index("\n(let* ((input (read)))")]
        entry_values = "".join(f"\n#'{name}\n" for name in ENTRY_POINTS[name])
        kernel.write_text(definitions + entry_values)
        ir = OUT / f"{name}-norn.ll"
        with ir.open("w") as stream:
            cmd = [ROOT / "nornc", kernel]
            print("+", *cmd, ">", ir, flush=True)
            subprocess.run(cmd, stdout=stream, check=True)
            print("define void @prepare() { call void @norn_entry(ptr null) ret void }", file=stream)
            if name == "list":
                print("""define ptr @build(i64 %size) {
  %word = call tailcc i64 @norn_function_0(ptr null, i64 %size, i64 0)
  %head = inttoptr i64 %word to ptr
  ret ptr %head
}
define i64 @sum(ptr %head) {
  %word = ptrtoint ptr %head to i64
  %total = call tailcc i64 @norn_function_1(ptr null, i64 %word, i64 0)
  ret i64 %total
}""", file=stream)
            else:
                slot = 0 if name == "fib" else 1
                args = "i64 %input" if name == "fib" else "i64 %input, i64 17"
                print(f"""define i64 @compute(i64 %input) {{
  %answer = call tailcc i64 @norn_function_{slot}(ptr null, {args})
  ret i64 %answer
}}""", file=stream)
        obj = OUT / f"{name}-norn.o"
        command(*arch, "-O3", "-Wno-override-module", "-c", ir, "-o", obj)
        command(*arch, *CFLAGS, f"-DAUDIT_{name}", SOURCE / "driver.c",
                runtime, obj, "-o", OUT / f"{name}-norn")
        command(*arch, *CFLAGS, f"-DBENCH_{name}", f"-DAUDIT_{name}", "-I.",
                SOURCE / "c-adapter.c", SOURCE / "driver.c", "-o", OUT / f"{name}-c")
        if name == "list":
            command(*arch, *CFLAGS, "-DBENCH_list", "-DAUDIT_list", "-DAUDIT_NODE_MALLOC",
                    "-I.", SOURCE / "c-adapter.c", SOURCE / "driver.c", "-o", OUT / "list-c-malloc")

def measure(binary, workload, expected):
    with tempfile.TemporaryFile() as stream:
        child = subprocess.Popen([binary, str(workload), str(expected)], stdout=stream)
        _, status, usage = os.wait4(child.pid, 0)
        child.returncode = os.waitstatus_to_exitcode(status)
        if child.returncode:
            raise subprocess.CalledProcessError(child.returncode, [binary])
        stream.seek(0)
        fields = stream.read().decode().split()
    return [float(x) for x in fields] + [usage.ru_maxrss / 2**20]

def main():
    os.chdir(ROOT)
    ap = argparse.ArgumentParser()
    ap.add_argument("--build-only", action="store_true")
    ap.add_argument("--measure-only", action="store_true")
    opts = ap.parse_args()
    if not opts.measure_only:
        build()
    if opts.build_only:
        return
    for name, (workload, expected) in CASES.items():
        both = [OUT / f"{name}-{kind}" for kind in ("norn", "c")]
        if name == "list":
            both.append(OUT / "list-c-malloc")
        samples = {path: [] for path in both}
        for i in range(10):
            for binary in both if i % 2 == 0 else reversed(both):
                sample = measure(binary, workload, expected)
                samples[binary].append(sample)
                print(name, binary.name, i+1, *sample, flush=True)
        for binary in both:
            rows = samples[binary]
            medians = [statistics.median(c) for c in zip(*rows)]
            print("SUMMARY", name, binary.name, *medians,
                  "min_timed_seconds", min(row[0] for row in rows),
                  "peak_MiB", max(row[-1] for row in rows),
                  "bytes", binary.stat().st_size, flush=True)

if __name__ == "__main__":
    main()
