"""Check raw file bytes and ensure the first record is returned before pipe EOF."""

from pathlib import Path
import select
import subprocess
import sys
import tempfile


program = sys.argv[1]


def run(mode, payload=b"", *args):
    return subprocess.check_output([program, mode, *args], input=payload)


assert run("limited", b"\n1234\nabc") == (
    b'(1 invalid-line-limit)\neof\n""\n(2 line-too-long)\neof\n"abc"\neof\n'
)
assert run("mixed", b"42 ; raw comment\n17 end\n") == b'42\n" ; raw comment"\n17\n" end"\n'
wide = b"x" * 65536 + b"y" * 4096
assert run("wide", wide + b"\n tail") == b'"' + wide + b'"\n" tail"\n'
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / "raw"
    path.write_bytes(b"\x00 \xff\r\nlast")
    assert run("file", b"", str(path)) == b'"\x00 \xff\r"\n"last"\n'

with subprocess.Popen([program, "pipe"], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as pipe:
    try:
        pipe.stdin.write(b"first\n")
        pipe.stdin.flush()
        ready, _, _ = select.select([pipe.stdout], [], [], 5)
        assert ready, "read-line waited for input after the LF"
        assert pipe.stdout.readline() == b'"first"\n'
        pipe.stdin.write(b"second\n")
        pipe.stdin.close()
        assert pipe.communicate(timeout=5)[0] == b'"second"\n'
        assert pipe.returncode == 0
    finally:
        if pipe.poll() is None:
            pipe.kill()

print("Raw line bytes, bounds, recovery, and live streaming passed.")
