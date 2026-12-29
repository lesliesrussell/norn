"""Compare four languages, including both Norn readers, on identical inputs."""
import argparse
import io
import os
from pathlib import Path
import platform
import statistics
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def sales_data(path, count):
    regions = 128
    rows = [[0] * 5 for _ in range(regions)]
    with path.open("w") as stream:
        print(regions, file=stream)
        for i in range(count):
            region, units, price = i % regions, i % 34 - 9, i % 100000
            print(f"({region} {units} {price})", file=stream)
            row = rows[region]
            row[0] += 1
            if units < 0:
                row[2] -= units
                row[4] -= units * price
            else:
                row[1] += units
                row[3] += units * price
    rows.append([sum(column) for column in zip(*rows)])
    expected = io.StringIO()
    print("region,orders,sold_units,returned_units,sales_cents,refund_cents,net_cents", file=expected)
    for index, row in enumerate(rows):
        print("total" if index == regions else index, *row, row[3] - row[4], sep=",", file=expected)
    return expected.getvalue().encode()


def graph_data(path, vertices):
    with path.open("w") as stream:
        print(vertices, 3 * (vertices - 2) - 1, 0, vertices - 1, file=stream)
        # Each intermediate vertex is at distance one. Its edge to the
        # destination repeatedly decreases the destination's heap key.
        for vertex in range(1, vertices - 1):
            print(0, vertex, 1, file=stream)
            print(vertex, vertices - 1, vertices - vertex, file=stream)
            if vertex + 1 < vertices - 1:
                print(vertex, vertex + 1, 3, file=stream)
    return f"distance 3\npath (0 {vertices - 2} {vertices - 1})\n".encode()


def build(directory, arch, cc):
    env = {**os.environ, "CC": cc, "NORN_CC": cc, "NORN_ARCH": arch}
    subprocess.run(["just", "build"], cwd=ROOT, env=env, check=True)
    subprocess.run([cc, "-arch", arch, "-std=c17", "-O3", "-Wall", "-Wextra", "-Werror",
                    HERE / "workloads.c", "-o", directory / "workloads-c"], check=True)
    go_arch = {"arm64": "arm64", "x86_64": "amd64"}[arch]
    subprocess.run(["go", "build", "-o", directory / "workloads-go", HERE / "workloads.go"],
                   env={**os.environ, "GOOS": "darwin", "GOARCH": go_arch}, check=True)
    for workload in ("sales-report", "shortest-path"):
        for source, name in (("main.norn", workload), ("direct.norn", f"{workload}-direct")):
            subprocess.run([ROOT / "nornc", ROOT / "examples" / workload / source,
                            "-o", directory / name], cwd=ROOT, env=env, check=True)


def run(command, path, expected):
    with path.open("rb") as source, tempfile.TemporaryFile() as output:
        start = time.monotonic_ns()
        child = subprocess.Popen(command, stdin=source, stdout=output)
        _, status, usage = os.wait4(child.pid, 0)
        elapsed = (time.monotonic_ns() - start) / 1e6
        child.returncode = os.waitstatus_to_exitcode(status)
        if child.returncode:
            raise subprocess.CalledProcessError(child.returncode, command)
        output.seek(0)
        if output.read() != expected:
            raise RuntimeError(f"{command[0]} produced different output on {path.name}")
    return elapsed, usage.ru_maxrss / 2**20


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--orders", type=int, default=300000)
    parser.add_argument("--vertices", type=int, default=50000)
    parser.add_argument("--samples", type=int, default=7)
    args = parser.parse_args()
    if args.orders < 1 or args.vertices < 3 or args.samples < 1:
        parser.error("use at least one order, three vertices, and one sample")
    arch = platform.machine()
    if sys.platform != "darwin" or arch not in ("arm64", "x86_64"):
        parser.error("the native comparison requires macOS on arm64 or x86-64")
    cc = os.environ.get("CC", "cc")
    with tempfile.TemporaryDirectory(prefix="norn-example-bench-") as tmp:
        directory = Path(tmp)
        build(directory, arch, cc)
        print(f"{arch} macOS, {args.samples} interleaved samples per language", flush=True)
        print("| Workload | Language | Median ms | Relative to C | Peak RSS MiB |")
        print("| --- | --- | ---: | ---: | ---: |", flush=True)
        workloads = [
            ("sales-report", args.orders, sales_data),
            ("shortest-path", args.vertices, graph_data),
        ]
        for workload, size, generate in workloads:
            path = directory / f"{workload}.input"
            expected = generate(path, size)
            commands = {
                "Norn": [directory / workload],
                "Norn direct": [directory / f"{workload}-direct"],
                "Go": [directory / "workloads-go", workload],
                "Python": [sys.executable, HERE / "workloads.py", workload],
                "C": [directory / "workloads-c", workload],
            }
            samples = {language: [] for language in commands}
            languages = list(commands)
            for language, command in commands.items():
                run(command, path, expected)
            for round_number in range(args.samples):
                offset = round_number % len(languages)
                order = languages[offset:] + languages[:offset]
                for language in order:
                    samples[language].append(run(commands[language], path, expected))
            medians = {language: statistics.median(elapsed for elapsed, _ in rows)
                       for language, rows in samples.items()}
            for language, rows in samples.items():
                milliseconds = medians[language]
                memory = max(rss for _, rss in rows)
                print(f"| {workload} ({size:,}) | {language} | {milliseconds:.2f} | "
                      f"{milliseconds / medians['C']:.2f}× | {memory:.2f} |", flush=True)


if __name__ == "__main__":
    main()
