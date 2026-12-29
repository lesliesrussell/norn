"""Check byte-oriented Norn strings against Python bytes and integers."""
import os
import random
import re
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

SEED = 0x535452
MIN = -(1 << 63)
MAX = (1 << 63) - 1


def quoted(data):
    return b'"' + data.replace(b"\\", b"\\\\").replace(b'"', b'\\"') + b'"'


def parsed(data):
    if not re.fullmatch(rb"[+-]?[0-9]+", data):
        return b"(invalid " + quoted(data) + b")"
    value = int(data)
    if value < MIN or value > MAX:
        return b"(overflow " + quoted(data) + b")"
    return str(value).encode()


def number_text(value):
    return str(value).encode()


def check(program):
    rng = random.Random(SEED)
    alpha = ["a", "b", "é", "日", "🙂", '\\', '"', '\n', '\x00']
    samples = [
        (b"", b"", MIN, b"-9223372036854775808"),
        (b"\x00a\x00", b"\x00b\x00", MAX, b"9223372036854775807"),
        ("é🙂".encode(), b"\x00", -1, b"9223372036854775808"),
        (b'a' * 200000, b"Z", 0, b"-9223372036854775809"),
    ]
    for i in range(128):
        data = "".join(rng.choices(alpha, k=rng.randrange(80))).encode()
        other = data if i % 3 == 0 else data + b"\x00x"
        integer = rng.randint(MIN, MAX)
        spelling = rng.choice([number_text(integer), b"+007", b"-000", b"-", b"",
                               b" 5", b"5 ", b"5\x00", b"1.5", b"1/2",
                               b"0000009223372036854775808", b"0" * 100 + b"7"])
        samples.append((data, other, integer, spelling))

    source = [number_text(len(samples))]
    expected = []
    for data, other, integer, spelling in samples:
        start = rng.randrange(len(data) + 1)
        end = rng.randrange(start, len(data) + 1)
        source.extend([quoted(data), quoted(other), number_text(start), number_text(end),
                       number_text(integer), quoted(spelling)])
        equals = b"t" if data == other else b"nil"
        expected.extend([number_text(len(data)), number_text(data[0] if data else -1),
                         number_text(data[-1] if data else -1), quoted(data[start:end]),
                         quoted(data[start:]), b'""', quoted(data + other + data), b'""',
                         equals, equals, quoted(number_text(integer)), parsed(spelling)])

    def invoke(*args, data=b""):
        return subprocess.run([program, *args], input=data, capture_output=True, timeout=30)

    result = invoke("sample", data=b"\n".join(source) + b"\n")
    wanted = b"\n".join(expected) + b"\n"
    if result.returncode or result.stdout != wanted:
        for offset, (actual, expect) in enumerate(zip(result.stdout, wanted)):
            if actual != expect:
                break
        else:
            offset = min(len(result.stdout), len(wanted))
        raise AssertionError(f"exit {result.returncode}, mismatch at byte {offset}: "
                             f"actual {result.stdout[offset:offset + 80]!r}, "
                             f"expected {wanted[offset:offset + 80]!r}, stderr {result.stderr!r}")

    for mode in ("byte-negative", "byte-end", "byte-empty",
                 "subseq-negative", "subseq-reversed", "subseq-overrun"):
        result = invoke(mode)
        assert result.returncode and b"out of" in result.stderr, (mode, result)

    payload = b'prefix\x00suffix\n' + "日🙂".encode()
    result = invoke("mixed-length", data=quoted(payload))
    assert result.returncode == 0 and result.stdout == number_text(len(payload)) + b"\n", result
    argument = "abc日🙂"
    result = invoke("argv", argument)
    assert result.returncode == 0, result
    assert result.stdout == number_text(len(argument.encode())) + b"\n" + quoted(argument.encode()) + b"\n", result
    with tempfile.TemporaryDirectory() as directory:
        path = str(Path(directory) / "data.txt")
        Path(path).write_bytes(payload)
        result = invoke("file", path)
        assert result.returncode == 0 and result.stdout == payload, result
        result = invoke("zero-path", path, data=quoted(b"\x00extra"))
        assert result.returncode and b"io-error" in result.stderr and not result.stdout, result


def literal_check(compiler, seed, arch):
    literal = b'a\x00' + "é".encode() + b'z'
    text = quoted(literal)
    wanted = b"5\n0\n" + quoted(literal) + b"\n"
    with tempfile.TemporaryDirectory() as directory:
        tmp = Path(directory)
        path = tmp / "literals.norn"
        path.write_bytes(b"(prin1 (length " + text + b")) (terpri)\n"
                         b"(prin1 (string-byte " + text + b" 1)) (terpri)\n"
                         b"(prin1 (car '(" + text + b"))) (terpri)\n")
        binary = tmp / "native"
        subprocess.run([compiler, path, "-o", binary], check=True, timeout=20)
        assert subprocess.check_output([binary], timeout=5) == wanted
        c_source = tmp / "seed.c"
        c_source.write_bytes(subprocess.check_output([seed, path], timeout=20))
        binary = tmp / "seed"
        subprocess.run([os.environ.get("NORN_CC", "cc"), "-arch", arch, "-O1", "-std=c17",
                        *shlex.split(os.environ.get("CPPFLAGS", "")), "-I.", "-Ibuild", c_source,
                        "-o", binary], check=True, timeout=30)
        assert subprocess.check_output([binary], timeout=5) == wanted


if __name__ == "__main__":
    try:
        check(sys.argv[1])
        if len(sys.argv) > 2:
            literal_check(*sys.argv[2:])
    except Exception:
        print(f"string basics seed: {SEED:#x}", file=sys.stderr)
        raise
