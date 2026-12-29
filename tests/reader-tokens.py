"""Check atom scanning with real buffered input and read boundaries."""
import subprocess
import sys
import tempfile


def read(data):
    with tempfile.TemporaryFile() as source:
        source.write(data)
        source.seek(0)
        return subprocess.run(sys.argv[1:], stdin=source, capture_output=True, timeout=5)


def succeeds(data, expected):
    result = read(data)
    assert result.returncode == 0 and result.stdout == expected, result


def rejects(data, message):
    result = read(data)
    assert result.returncode != 0 and message in result.stderr, result


succeeds(b"", b"")
succeeds(b"(1 (2 \"text\") -9223372036854775808) '(3)",
         b'(1 (2 "text") -9223372036854775808)\n(quote (3))\n')
succeeds(b"\n; comment\n", b"")
succeeds(b" " * 65534 + b"-9223372036854775808 9223372036854775807",
         b"-9223372036854775808\n9223372036854775807\n")
succeeds(b" " * 65535 + b"MiXeD mixed |MiXeD| |a\\|b| nil NIL",
         b"mixed\nmixed\n|MiXeD|\n|a\\|b|\nnil\nnil\n")
succeeds(b"A" * 200000, b"a" * 200000 + b"\n")
succeeds(b"0" * 200000 + b"42", b"42\n")
rejects(b"\n9223372036854775808", b"<stdin>:2: integer out of range")
rejects(b"-9223372036854775809", b"integer out of range")
rejects(b"9" * 200000, b"integer out of range")
rejects(b"\n(1 2", b"<stdin>:2: unterminated list")
rejects(b"|abc\\", b"invalid symbol escape")
rejects(b"hello\x01world", b"reserved control byte")

succeeds(b"1+ 1- + - ... |1.5|", b"1+\n1-\n+\n-\n...\n|1.5|\n")
for token in (b"1.5", b".5", b"-2.5", b"1/2", b"1e5", b"+.5", b"7x"):
    rejects(b"\n" + token, b"<stdin>:2: unsupported number: " + token)
rejects(b" " * 65534 + b"1e5", b"<stdin>:1: unsupported number: 1e5")
