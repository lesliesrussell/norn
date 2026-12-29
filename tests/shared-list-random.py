"""Compare randomized shared spines with independent Python lists."""
import random
import subprocess
import sys

SEED = 0x4E4F524E


def norn_list(values):
    return "(" + " ".join(map(str, values)) + ")" if values else "nil"


def observed(values):
    return f"({norn_list(values)} {norn_list(values[:2])})"


def check(program):
    rng = random.Random(SEED)
    trials = 192
    inputs = [norn_list([trials])]
    expected = []

    def sample(length):
        return [rng.choice([-(1 << 63), (1 << 63) - 1, rng.randint(-997, 997)])
                for _ in range(length)]

    for trial in range(trials):
        # Cover all combinations of empty and nonempty spines.
        lengths = [rng.randint(1, 12) if trial & (1 << bit) else 0 for bit in range(3)]
        prefix, other, tail = map(sample, lengths)
        shared = prefix + tail
        nested = other + shared
        inputs.extend(map(norn_list, (prefix, other, tail, nested)))
        expected.extend(map(observed, (nested, other + tail, shared, nested)))

    actual = subprocess.run([program], input="\n".join(inputs) + "\n", text=True,
                            capture_output=True, timeout=30)
    if actual.returncode:
        raise RuntimeError(f"exit {actual.returncode}\n{actual.stderr}")
    lines = actual.stdout.splitlines()
    if lines != expected:
        for index, (want, got) in enumerate(zip(expected, lines)):
            if want != got:
                raise AssertionError(f"trial {index // 4}, result {index % 4}: "
                                     f"expected {want}, got {got}")
        raise AssertionError(f"expected {len(expected)} results, got {len(lines)}")


if __name__ == "__main__":
    try:
        check(sys.argv[1])
    except Exception:
        print(f"shared-list seed: {SEED:#x}", file=sys.stderr)
        raise
