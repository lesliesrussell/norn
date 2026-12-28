import argparse
import os
from pathlib import Path
import statistics
import subprocess
import tempfile

SOURCE = Path(__file__).resolve().parent
ROOT = SOURCE.parents[1]
OUT = ROOT / "build/benchmark-audit"
OUT.mkdir(parents=True, exist_ok=True)
CASES = {"fib": (25, 75025), "arithmetic": (100000, 625017),
         "list": (10000, 50005000)}
CC = os.environ.get("CC", "cc")
ARCH = (CC, "-arch", "x86_64")
CFLAGS = ("-std=c17", "-O3", "-Wall", "-Wextra", "-Werror")

def command(*args):
    print("+", " ".join(map(str, args)), flush=True)
    subprocess.run(args, check=True, env={**os.environ, "NORN_CC": CC})

def build():
    for name in CASES:
        source = ROOT / f"benchmarks/{name}.norn"
        kernel = OUT / f"{name}-kernels.norn"
        text = source.read_text()
        kernel.write_text(text[:text.index("\n(let* ((input (read)))")] + "\n")
        asm = OUT / f"{name}-norn.s"
        with asm.open("w") as f:
            cmd = [ROOT / "nornc", kernel]
            print("+", *cmd, ">", asm, flush=True)
            subprocess.run(cmd, stdout=f, check=True)
        # Expose the existing global closure slots, without modifying their code.
        with asm.open("a") as f:
            print(".text", file=f)
            for i in range(2 if name == "list" else 1):
                slot = i if name == "list" else (1 if name == "arithmetic" else 0)
                print(f".globl _audit_function{i}\n_audit_function{i}:"
                      f"\nmovq L_norn_g{slot}(%rip), %rax\nret", file=f)
        command(*ARCH, "-c", asm, "-o", OUT / f"{name}-norn.o")
        command(*ARCH, *CFLAGS, "-I.", "-Ibuild", f"-DAUDIT_{name}", "-c",
                SOURCE / "norn-adapter.c", "-o", OUT / f"{name}-adapter.o")
        command(*ARCH, *CFLAGS, f"-DAUDIT_{name}", SOURCE / "driver.c",
                OUT / f"{name}-adapter.o", OUT / f"{name}-norn.o", "-o", OUT / f"{name}-norn")
        command(*ARCH, *CFLAGS, f"-DBENCH_{name}", f"-DAUDIT_{name}", "-I.",
                SOURCE / "c-adapter.c", SOURCE / "driver.c", "-o", OUT / f"{name}-c")
        command(*ARCH, *CFLAGS, f"-DBENCH_{name}", "-S", ROOT / "benchmarks/reference.c",
                "-o", OUT / f"{name}-c.s")
        command(*ARCH, *CFLAGS, f"-DBENCH_{name}", f"-DAUDIT_{name}", "-I.",
                "-S", SOURCE / "c-adapter.c", "-o", OUT / f"{name}-c-adapter.s")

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
