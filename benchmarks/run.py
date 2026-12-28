#!/usr/bin/env python3
"""Build matching native benchmarks and report wall time, RSS and file size."""

import argparse
import os
from pathlib import Path
import platform
import statistics
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
TARGET = ("-arch", os.environ.get("NORN_ARCH", platform.machine()))
WORKLOADS = {"fib": 25, "arithmetic": 100_000, "list": 10_000, "array": 10_000_000}


def build(source, trial_dir, cc):
    name = source.stem
    object_file = trial_dir / f"{name}.o"
    norn = trial_dir / f"{name}-norn"
    reference = trial_dir / f"{name}-c"
    subprocess.run([ROOT / "nornc", source, "-o", object_file], check=True,
                   env={**os.environ, "NORN_CC": cc})
    subprocess.run([cc, *TARGET, object_file, ROOT / "build/norn-runtime.o", "-o", norn],
                   check=True)
    subprocess.run([cc, *TARGET, "-std=c17", "-O3", "-Wall", "-Wextra", "-Werror",
                    f"-DBENCH_{name}", ROOT / "benchmarks/reference.c", "-o", reference],
                   check=True)
    return norn, reference


def measure(binary, workload):
    # File-backed stdio lets wait4 report per-child RSS without pipe deadlocks.
    with tempfile.TemporaryFile() as input_file, tempfile.TemporaryFile() as output_file:
        input_file.write(f"{workload}\n".encode())
        input_file.seek(0)
        start = time.perf_counter_ns()
        child = subprocess.Popen([binary], stdin=input_file, stdout=output_file)
        _, status, usage = os.wait4(child.pid, 0)
        elapsed = (time.perf_counter_ns() - start) / 1e6
        child.returncode = os.waitstatus_to_exitcode(status)
        if child.returncode != 0:
            raise subprocess.CalledProcessError(child.returncode, [binary])
        output_file.seek(0)
        result = int(output_file.read())
    return result, elapsed, usage.ru_maxrss


def check_result(name, samples, workload):
    if name == "fib":
        previous, expected = 1, 0
        for _ in range(workload):
            previous, expected = previous + expected, previous
    elif name == "arithmetic":
        expected = 17
        for _ in range(workload):
            expected = (expected * 2 + 7) % 1_000_000
    else:
        expected = workload * (workload + 1) // 2
    if any(value != expected for value, _, _ in samples):
        raise RuntimeError(f"{name} returned a result other than {expected}")


def main():
    options = argparse.ArgumentParser(description=__doc__)
    options.add_argument("--samples", type=int, default=5)
    options.add_argument("--stage", required=True)
    args = options.parse_args()
    if args.samples < 1:
        options.error("--samples must be positive")
    cc = os.environ.get("CC", "cc")
    compiler = subprocess.check_output([cc, "--version"], text=True).splitlines()[0]
    print(f"## {args.stage}\n")
    print(f"{platform.system()} {platform.release()} on {platform.machine()}. "
          f"Executables target {TARGET[1]}. C reference built with {compiler} at `-O3`.")
    print(f"{args.samples} timed samples per executable after one warm-up. "
          f"Norn compiler size {(ROOT / 'nornc').stat().st_size:,} bytes.\n")
    print("| Workload (input) | Norn ms | C ms | Norn/C | Norn peak MiB | C peak MiB | Norn bytes | C bytes |")
    print("| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |")
    with tempfile.TemporaryDirectory(prefix="norn-bench-") as trial_dir:
        for name, workload in WORKLOADS.items():
            source = ROOT / f"benchmarks/{name}.norn"
            if name == "array" and not source.exists():
                print("| Array sum (pending arrays) | — | — | — | — | — | — | — |")
                continue
            binaries = build(source, Path(trial_dir), cc)
            samples = {binary: [] for binary in binaries}
            for i in range(args.samples + 1):
                order = binaries if i % 2 == 0 else binaries[::-1]
                for binary in order:
                    sample = measure(binary, workload)
                    check_result(name, [sample], workload)
                    if i:
                        samples[binary].append(sample)
            norn, reference = binaries
            norn_ms, c_ms = (statistics.median(sample[1] for sample in samples[binary])
                             for binary in binaries)
            norn_rss, c_rss = (max(sample[2] for sample in samples[binary]) / 2**20
                               for binary in binaries)
            print(f"| {name} ({workload:,}) | {norn_ms:.3f} | {c_ms:.3f} | {norn_ms/c_ms:.2f}× "
                  f"| {norn_rss:.2f} | {c_rss:.2f} | {norn.stat().st_size:,} "
                  f"| {reference.stat().st_size:,} |")


if __name__ == "__main__":
    main()
