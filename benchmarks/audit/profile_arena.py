"""Attribute runtime operations to the Norn function making each call."""
import argparse
from collections import Counter
from pathlib import Path
import os
import re
import subprocess
import sys

sys.dont_write_bytecode = True

from arena_rebuild import BUILD, ROOT, prepare, run


def instrument_ir(ir, source):
    slots = list(dict.fromkeys(re.findall(r"^\((?:defun|defparameter|defvar) ([^\s()]+)",
                                        source, re.M)))
    names = ["runtime/driver"]
    output = ["declare void @nr_profile_site(i32)", "declare void @nr_profile_inline(i32)"]
    site = 0
    for line in ir.splitlines():
        match = re.match(r"define .*@([^ (]+)\(", line)
        if match:
            symbol = match[1]
            function = re.fullmatch(r"norn_(?:function|borrowed)_(\d+)", symbol)
            if function and int(function[1]) < len(slots):
                names.append(slots[int(function[1])])
            else:
                names.append(symbol)
            site = len(names) - 1
        # An inlined helper keeps its Norn caller's attribution.
        if re.search(r"\bcall\b.*@(nr_|norn_(?:list|sexp|shared_sexp)_(?:retain|release))", line) and not (
            match or "nr_profile_site" in line or (site and names[site].startswith(("norn_list_", "norn_sexp_", "norn_shared_sexp_")))
        ):
            output.append(f"  call void @nr_profile_site(i32 {site})")
        output.append(line)
        if site and (line, names[site]) in (
            ("increment:", "norn_list_retain"), ("decrement:", "norn_list_release")
        ):
            # Null cells do no work, and slow paths are counted in the runtime.
            output.append(f"  call void @nr_profile_inline(i32 {int(line == 'decrement:')})")
    return "\n".join(output), names


def instrument_runtime(source, count):
    hooks = {
        "RETAIN": ["retain_value", "nr_word_list_retain", "nr_sexp_retain",
                   "nr_mixed_list_retain", "nr_record_retain", "nr_retain_string",
                   "nr_closure_retain"],
        "RELEASE": ["release_value", "nr_word_list_release", "nr_sexp_release",
                    "nr_mixed_list_release", "nr_record_release", "nr_release_string",
                    "nr_closure_release", "nr_take_mixed_cdr", "nr_take_word_cdr"],
        "ALLOCATE": ["allocate_managed", "interned_symbol", "constant_string_value"],
        "FREE": ["free_managed"],
        "BOX": ["box", "box_integer", "nr_box_list", "nr_box_word_list", "nr_box_function",
                "nr_box_record"],
    }
    box_tags = {"box": "value.tag", "box_integer": "INT", "nr_box_list": "PAIR",
                "nr_box_word_list": "TYPED_LIST", "nr_box_function": "FN", "nr_box_record": "RECORD"}
    # Insert after function bodies, skipping the forward declarations.
    for kind, functions in hooks.items():
        for name in functions:
            code = f"PROFILE_BOX({box_tags[name]})" if kind == "BOX" else f"PROFILE({kind})"
            if name in ("interned_symbol", "constant_string_value"):
                # Count actual allocations rather than intern-table probes.
                signature = re.search(rf"\b{name}\([^;\n]*\) \{{", source)
                if not signature:
                    raise ValueError(name)
                suffix = source[signature.end():]
                malloc = re.search(r"\n    [^\n;]*\bmalloc\(", suffix)
                if not malloc:
                    raise ValueError(f"missing allocation for {name}")
                at = signature.end() + malloc.start()
                source = source[:at] + f"\n    {code};" + source[at:]
            else:
                source, total = re.subn(rf"(\b{name}\([^;\n]*\) \{{)",
                                        rf"\1\n    {code};", source)
                if not total:
                    raise ValueError(f"missing profiling hook for {name}")
    # Include the profiler after the runtime header's POSIX feature macros.
    header = Path(__file__).with_name("arena_profile.h").read_text().replace("@SITES@", str(count))
    source = source.replace('#include "norn_runtime.h"', '#include "norn_runtime.h"\n' + header, 1)
    source = source.replace("int main(int argc, char **argv) {",
                            "int main(int argc, char **argv) {\n    if (atexit(profile_report)) return 1;\n    profile_start();", 1)
    return source


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--arena-compiler", type=Path)
    args = parser.parse_args()
    benchmark, binaries, _ = prepare(args.arena_compiler)
    ir = subprocess.check_output([ROOT / "nornc", benchmark], text=True, cwd=ROOT)
    ir, names = instrument_ir(ir, benchmark.read_text())
    ll, source = BUILD / "profile.ll", BUILD / "profile-runtime.c"
    ll.write_text(ir)
    source.write_text(instrument_runtime((ROOT / "native_runtime.c").read_text(), len(names)))
    cc, arch = os.getenv("CC", "cc"), os.getenv("NORN_ARCH") or os.uname().machine
    obj, runtime, binary = BUILD / "profile.o", BUILD / "profile-runtime.o", BUILD / "profile"
    run([cc, "-arch", arch, "-O3", "-Wno-override-module", "-x", "ir", "-c", ll, "-o", obj])
    run([cc, "-arch", arch, "-O2", "-DNORN_COMPILER_DRIVER", "-I.", "-Ibuild", "-c", source, "-o", runtime])
    run([cc, "-arch", arch, obj, runtime, "-o", binary])
    proc = run([binary, benchmark], capture_output=True)
    expected = subprocess.check_output([binaries["arena"], benchmark], cwd=ROOT)
    if proc.stdout != expected:
        raise SystemExit("instrumented compiler changed IR")
    counts = [Counter() for _ in range(5)]
    boxes = []
    for line in proc.stderr.decode().splitlines():
        kind, *rest = line.split()
        if kind == "COUNT":
            k, site, total = map(int, rest)
            counts[k][names[site]] += total
        elif kind == "BOX":
            boxes.append(tuple(map(int, rest)))
        else:
            raise ValueError(line)
    k_names = ["retain", "release", "box", "allocate", "free"]
    for k, label in enumerate(k_names):
        calls = sum(counts[k].values())
        print(f"{label}: {calls:,} operations")
        if k < 3:
            for name, n in counts[k].most_common(20):
                print(f"  {n:12,}  {name}")
    tags = ["unset", "nil", "integer", "symbol", "string", "mixed list",
            "typed list", "function", "end", "record"]
    for tag, total, allocs in boxes:
        print(f"box {tags[tag]}: {total:,}; mallocs inside boxing: {allocs:,}")

    runtime, binary = BUILD / "sample-runtime.o", BUILD / "sample"
    run([cc, "-arch", arch, "-O2", "-DNORN_COMPILER_DRIVER", "-DNORN_PROFILE_TIMING",
         "-I.", "-Ibuild", "-c", source, "-o", runtime])
    run([cc, "-arch", arch, obj, runtime, "-o", binary])
    ticks = Counter()
    for _ in range(5):
        sample = run([binary, benchmark], capture_output=True)
        if sample.stdout != expected:
            raise SystemExit("sampled compiler changed IR")
        for line in sample.stderr.decode().splitlines():
            kind, code, count = line.split()
            if kind != "TICKS":
                raise ValueError(line)
            ticks[int(code)] += int(count)
    total = sum(ticks.values())
    if not total:
        raise SystemExit("no CPU timer samples arrived")
    print(f"Exclusive CPU samples ({total:,}); no double counting across categories")
    for k, label in enumerate(k_names + ["other"]):
        print(f"  {label:8} {ticks[k]:6,} {ticks[k]/total:6.1%}")


if __name__ == "__main__":
    main()
