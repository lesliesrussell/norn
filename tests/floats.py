"""Check binary64 printing, parsing, and arithmetic against Python."""
import ast
import math
import random
import struct
import subprocess
import sys

SEED = 0x464C4F4154


def run(data):
    return subprocess.run([sys.argv[1]], input=data, capture_output=True, timeout=25)


def bits(value):
    return struct.pack(">d", value)


def check():
    result = run(b"check\n")
    assert result.returncode == 0, result
    lines = result.stdout.splitlines()
    assert len(lines) == 9, lines
    checks = lines[0].strip(b"()").split()
    assert checks == [b"t"] * 47, checks
    assert lines[1] == b"(-3 3 -4 -3 2 4 -2 -4 4 -2 -4 -3 -9223372036854775808)", lines[1]
    assert lines[2:7] == [b"3.0", b"-0.0", b"-0.0", b"+inf.0", b"+nan.0"], lines
    assert float(lines[7]) == 0.0025 and lines[8] == b'"1/2"', lines

    for mode in (b"overflow\n", b"bounds\n"):
        result = run(mode)
        assert result.returncode and b"does not fit in an integer" in result.stderr, result

    rng = random.Random(SEED)
    samples = [0.0, -0.0, 5e-324, -5e-324, 2.2250738585072014e-308,
               -2.2250738585072014e-308, 1.7976931348623157e308, 3.0, 1e5, 1e-4]
    samples += [struct.unpack(">d", rng.getrandbits(64).to_bytes(8, "big"))[0]
                for _ in range(4096)]
    samples = [item for item in samples if math.isfinite(item)]
    spellings = [repr(item) for item in samples]
    request = "\n".join(f'{text} "{text}"' for text in spellings)
    result = run(f"roundtrip\n{len(samples)}\n{request}\n".encode())
    assert result.returncode == 0, result.stderr
    output = result.stdout.decode().splitlines()
    assert len(output) == 2 * len(samples)
    for value, spelling, printed, quoted in zip(samples, spellings, output[::2], output[1::2]):
        text = ast.literal_eval(quoted)
        assert printed == text, (spelling, printed, text)
        assert bits(float(text)) == bits(value), (spelling, text)
        assert "." in text or "e" in text, text
        assert len(text) <= len(spelling), (spelling, text)


try:
    check()
except Exception:
    print(f"float test seed: {SEED:#x}", file=sys.stderr)
    raise
