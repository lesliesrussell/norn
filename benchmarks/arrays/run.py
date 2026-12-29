#!/usr/bin/env python3
"""Compare native arm64 Norn with plain and checked C at -O3."""
import argparse
import os
from pathlib import Path
import re
import statistics
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--float", action="store_true", help="compare binary64 sum and matrix multiplication")
options = parser.parse_args()

os.chdir(Path(__file__).resolve().parents[2])
build = Path("build/float-array-benchmark" if options.float else "build/array-benchmark")
build.mkdir(parents=True, exist_ok=True)
cc = [os.environ.get("CC", "cc"), "-arch", "arm64", "-O3"]
driver = "benchmarks/audit/driver.c"
source = "benchmarks/arrays/kernels"
runtime = build / "runtime.c"
runtime.write_text('#define main norn_unused_main\n#include "native_runtime.c"\n')
obj = build / "runtime.o"
subprocess.run([*cc, "-std=c17", "-I.", "-Ibuild", "-c", runtime, "-o", obj], check=True)

cases = [
    ("sum", 100000, 5000050000),
    ("sort", 192, sum(i * i for i in range(1, 193))),
    ("matrix", 24, 2 * 24**3),
]
if options.float:
    cases = [(name, size, result) for name, size, result in cases if name != "sort"]
kernel_source = Path(source + ".norn").read_text()
for name, size, expected in cases:
    # Request just the named function and read its generated entry from its closure.
    kernel = build / f"{name}.norn"
    entry = f"run-float-{name}" if options.float else f"run-{name}"
    kernel.write_text(kernel_source + f"\n#'{entry}\n")
    ir = subprocess.check_output(["./nornc", kernel], text=True)
    entries = re.findall(r"^@norn_static_closure_\w+ = private constant .*?ptr @(norn_function_\d+)\b",
                         ir, re.MULTILINE)
    if len(entries) != 1:
        raise RuntimeError(f"expected one generated entry for {entry}, found {entries}")
    function = entries[0]
    path = build / (name + ".ll")
    path.write_text(ir + f"""
define void @prepare() {{
    call void @norn_entry(ptr null)
    ret void
}}
define i64 @compute(i64 %input) {{
    %answer = call tailcc i64 @{function}(ptr null, i64 %input)
    ret i64 %answer
}}
""")
    compiled = build / (name + ".o")
    subprocess.run([*cc, "-Wno-override-module", "-x", "ir", "-c", path, "-o", compiled], check=True)
    programs = {label: build / f"{name}-{label}" for label in ("norn", "plain", "checked")}
    subprocess.run([*cc, driver, compiled, obj, "-o", programs["norn"]], check=True)
    for label in ("plain", "checked"):
        flags = ["-DCHECKED"] if label == "checked" else []
        if options.float:
            flags.extend(["-DFLOAT_ELEMENTS", "-ffp-contract=off"])
        subprocess.run([*cc, f"-DARRAY_{name.upper()}", *flags, driver,
                        source + ".c", "-o", programs[label]], check=True)
    print(name, "executable bytes", {label: program.stat().st_size
                                    for label, program in programs.items()}, flush=True)
    samples = {label: [] for label in programs}
    memory = {label: [] for label in programs}
    for round_number in range(10):
        labels = list(programs)
        offset = round_number % len(labels)
        for label in labels[offset:] + labels[:offset]:
            with subprocess.Popen([programs[label], str(size), str(expected)],
                                  stdout=subprocess.PIPE, text=True) as child:
                _, status, usage = os.wait4(child.pid, 0)
                child.returncode = os.waitstatus_to_exitcode(status)
                if child.returncode:
                    raise subprocess.CalledProcessError(child.returncode, child.args)
                result = child.stdout.read().strip()
            elapsed, _, micros = result.split()
            if float(elapsed) < 1.0:
                raise RuntimeError(f"{name} {label} stopped before one second")
            samples[label].append(float(micros))
            memory[label].append(usage.ru_maxrss)
            print(name, size, expected, round_number + 1, label, result, usage.ru_maxrss, flush=True)
    medians = {label: statistics.median(values) for label, values in samples.items()}
    print(name, "median microseconds", medians,
          "relative to checked C", medians["norn"] / medians["checked"], flush=True)
    print(name, "median peak RSS bytes", {label: statistics.median(values)
                                        for label, values in memory.items()}, flush=True)
