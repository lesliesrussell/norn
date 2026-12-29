"""Compare the Norn list library with independent Python reference operations."""
import argparse
import functools
import random
import subprocess

SEED = 0x4C495350


def lisp(value):
    if value is True:
        return "t"
    if value is None or value is False:
        return "nil"
    if isinstance(value, (tuple, list)):
        return "(" + " ".join(map(lisp, value)) + ")" if value else "nil"
    return str(value)


def fixtures():
    rng = random.Random(SEED)
    cases = [([], 1, [], []), ([1], 1, [(1, 0)], [])]
    for _ in range(160):
        xs = [rng.randint(-9, 9) for _ in range(rng.randint(0, 24))]
        rows = [(value, i) for i, value in enumerate(xs)]
        other = [rng.randint(-9, 9) for _ in range(rng.randint(0, 8))]
        cases.append((xs, rng.randint(-10, 10), rows, other))

    result = ["(t t t nil 3 3)", "((5 10) (1 2 3) t t)"]
    source = [len(cases)]
    for xs, key, rows, other in cases:
        source.extend((xs, key, rows, other))

        def at(index):
            return xs[index] if index < len(xs) else None

        pos = xs.index(key) if key in xs else None
        expected = (
            len(xs), at(0), at(1), at(2), xs[1:], at(2), xs[2:], xs[-1:], xs[-3:], [],
            xs[::-1], xs + other + xs, [x + 1 for x in xs], xs,
            functools.reduce(int.__add__, xs, 10), sum(xs),
            key if pos is not None else None, pos, xs[pos:] if pos is not None else [],
            next((row for row in rows if row[0] == key), None),
            [x for x in xs if x != key], [x for x in xs if not x % 2],
            [x for x in xs if x % 2], [x for i, x in enumerate(xs) if x not in xs[i + 1:]],
            all(x > 0 for x in xs), next((x for x in xs if x > 0), None),
            sum(x % 2 for x in xs), sorted(xs), sorted(rows, key=lambda row: row[0]),
        )
        result.extend(map(lisp, expected))
    return "\n".join(map(lisp, source)) + "\n", result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program")
    parser.add_argument("--large", action="store_true")
    args = parser.parse_args()
    source, expected = ("-1\n", ["1000000", "1000000", "1000000", "999999", "500000", "500000500000"]
                        ) if args.large else fixtures()
    actual = subprocess.run([args.program], input=source, text=True, capture_output=True, timeout=150)
    if actual.returncode:
        raise SystemExit(f"list test seed {SEED:#x}: exit {actual.returncode}\n{actual.stderr}")
    lines = actual.stdout.splitlines()
    if lines != expected:
        for index, (want, got) in enumerate(zip(expected, lines)):
            if want != got:
                raise SystemExit(f"list test seed {SEED:#x}, line {index + 1}: {want!r} != {got!r}")
        raise SystemExit(f"list test seed {SEED:#x}: {len(expected)} lines expected, got {len(lines)}")


if __name__ == "__main__":
    main()
