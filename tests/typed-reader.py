"""Exercise typed data reads and input diagnostics."""
import subprocess
import sys
import tempfile
from pathlib import Path

program = sys.argv[1]


def invoke(data):
    with tempfile.TemporaryFile() as source:
        source.write(data)
        source.seek(0)
        return subprocess.run([program], stdin=source, capture_output=True, timeout=5)


result = invoke(b" " * 65532 + b"(-9223372036854775808 (\"hello\\\"world\")) ; trailing comment\n")
assert result.returncode == 0 and result.stdout == b'-9223372036854775808\n"hello\\"world"\nt\n', result

for source, line, reason in [
    (b"", 1, b"unexpected-end"),
    (b"(\n9223372036854775808", 2, b"integer-out-of-range"),
    (b"(-9223372036854775809", 1, b"integer-out-of-range"),
    (b'(1 ("open', 1, b"invalid-string"),
    (b'(1 (12))', 1, b"expected-string"),
    (b'(1 ("ok" 2))', 1, b"expected-list-end"),
    (b'(1 ("ok")))', 1, b"unexpected-list-end"),
]:
    result = invoke(source)
    detail = b':file "<stdin>" :line %d :reason %s' % (line, reason)
    assert result.returncode != 0 and detail in result.stderr, result

result = invoke(b'(9223372036854775807 ("' + b'a' * 200000 + b'"))')
assert result.returncode == 0
assert result.stdout == b'9223372036854775807\n"' + b'a' * 200000 + b'"\nt\n'

with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / "malformed.data"
    path.write_bytes(b"\n\n; comment\nnot-a-number\n")
    result = subprocess.run([program, path], capture_output=True, timeout=5)
    assert result.returncode == 0, result
    assert result.stdout == f'"{path}"\n4\nexpected-fixnum\n'.encode(), result

result = invoke(b"(7x")
assert result.returncode != 0 and b"<stdin>:1: unsupported number: 7x" in result.stderr, result

with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / "unsupported.data"
    path.write_bytes(b"\n1/2\n")
    result = subprocess.run([program, path], capture_output=True, timeout=5)
    assert result.returncode != 0 and f"{path}:2: unsupported number: 1/2".encode() in result.stderr, result

result = invoke(b'(1 ("\x00a\x00"))')
assert result.returncode == 0 and result.stdout == b'1\n"\x00a\x00"\nt\n', result
