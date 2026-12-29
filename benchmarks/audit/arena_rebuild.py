"""Build and time the historical compiler with identical input and IR."""
import argparse
import hashlib
import io
import os
from pathlib import Path
import shlex
import statistics
import subprocess
import tarfile
import time

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build" / "arena-rebuild"
ARENA = "8eb6b4f"
OUT_FIX = "ce870e4"
INPUT_SHA = "ae90b14ddb2ad74362da4b2bac52c83c5c63ef8fe31c95ba35a6398ded011fa8"


def source_at(revision):
    return subprocess.check_output(["git", "show", f"{revision}:bootstrap.norn"], cwd=ROOT)


def fixed_input():
    old, fixed = source_at(ARENA), source_at(OUT_FIX)
    first, next_definition = b"(defun out (parts)", b"(defun ir-line"
    source = (old[:old.index(first)] + fixed[fixed.index(first):fixed.index(next_definition)]
              + old[old.index(next_definition):])
    if hashlib.sha256(source).hexdigest() != INPUT_SHA:
        raise ValueError("the arena benchmark input changed")
    return source


def run(args, **kwargs):
    return subprocess.run(args, cwd=ROOT, check=True, **kwargs)


def historical_compiler(cc, arch):
    arena_tree = BUILD / "original"
    if not (arena_tree / "bootstrap.norn").exists():
        archive = subprocess.check_output(["git", "archive", ARENA], cwd=ROOT)
        arena_tree.mkdir(exist_ok=True)
        with tarfile.open(fileobj=io.BytesIO(archive)) as files:
            files.extractall(arena_tree, filter="data")
    run(["make", "-C", arena_tree, "-j1", f"CC={cc}", f"NORN_ARCH={arch}", "nornc"],
        stdout=subprocess.DEVNULL)
    return arena_tree / "nornc"


def prepare(arena_binary=None):
    BUILD.mkdir(parents=True, exist_ok=True)
    input_path = BUILD / "compiler.norn"
    input_path.write_bytes(fixed_input())
    cc = os.getenv("CC", "cc")
    arch = os.getenv("NORN_ARCH") or os.uname().machine
    historical = historical_compiler(cc, arch)
    arena = arena_binary or historical
    rebuilt = BUILD / "rebuilt"
    obj = BUILD / "rebuilt.o"
    run([ROOT / "nornc", input_path, "-o", obj], env={**os.environ, "NORN_ARCH": arch})
    # The archived compiler recognizes the old macro language and binary
    # append. Use its bundled macro source with the current runtime ABI.
    driver = BUILD / "archived-driver.o"
    compiler = shlex.split(cc)
    run([*compiler, "-arch", arch, "-O2", "-std=c17", "-DNORN_COMPILER_DRIVER",
         "-DNORN_ARCHIVED_MACROS", "-I", historical.parent / "build",
         "-c", ROOT / "native_runtime.c", "-o", driver])
    run([*compiler, "-arch", arch, "-Wl,-dead_strip", obj, driver, "-o", rebuilt])
    return input_path, {"arena": arena.resolve(), "rebuilt": rebuilt}, obj


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--arena-compiler", type=Path)
    args = parser.parse_args()
    input_path, binaries, obj = prepare(args.arena_compiler)
    ir = {key: subprocess.check_output([binary, input_path], cwd=ROOT)
          for key, binary in binaries.items()}
    if ir["arena"] != ir["rebuilt"]:
        raise SystemExit("the original and rebuilt arena compiler emitted different IR")
    print(f"Byte-identical IR ({len(ir['arena']):,} bytes), input SHA-256 {INPUT_SHA}")
    print(f"Rebuilt compiler object {obj.stat().st_size:,} bytes")
    samples = {key: [] for key in binaries}
    for sample in range(10):
        for key in list(binaries)[::(-1 if sample % 2 else 1)]:
            start = time.monotonic()
            with subprocess.Popen([binaries[key], input_path], cwd=ROOT,
                                  stdout=subprocess.DEVNULL) as process:
                _, status, usage = os.wait4(process.pid, 0)
                process.returncode = os.waitstatus_to_exitcode(status)
                if process.returncode:
                    raise subprocess.CalledProcessError(process.returncode, process.args)
            elapsed = time.monotonic() - start
            samples[key].append((elapsed, usage.ru_maxrss))
            print(f"{sample + 1:2} {key:8} {elapsed:.6f} s {usage.ru_maxrss} RSS bytes", flush=True)
    seconds = {}
    for key, rows in samples.items():
        seconds[key], rss = map(statistics.median, zip(*rows))
        print(f"{key:8} median {seconds[key]:.6f} s, {rss / 2**20:.2f} MiB peak RSS")
    print(f"Ratio {seconds['rebuilt'] / seconds['arena']:.3f}x")


if __name__ == "__main__":
    main()
