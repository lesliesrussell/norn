"""A form reader must respond before the sender closes its input."""
import os
import pty
import select
import subprocess
import sys
import time


def expect(fd, expected):
    received = bytearray()
    deadline = time.monotonic() + 5
    while not received.endswith(expected):
        remaining = deadline - time.monotonic()
        if remaining <= 0 or not select.select([fd], [], [], remaining)[0]:
            raise AssertionError(f"waiting for {expected!r}, received {received!r}")
        chunk = os.read(fd, 4096)
        if not chunk:
            raise AssertionError(f"unexpected EOF after {received!r}")
        received.extend(chunk)


def exercise(command, terminal):
    if terminal:
        sender, receiver = pty.openpty()
        process = subprocess.Popen(command, stdin=receiver, stdout=subprocess.PIPE)
        os.close(receiver)
    else:
        process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        sender = process.stdin.fileno()
    try:
        expect(process.stdout.fileno(), b"first> ")
        os.write(sender, b"123\n")
        expect(process.stdout.fileno(), b"123\nsecond> ")
        os.write(sender, b"456\n")
        expect(process.stdout.fileno(), b"456\n")
        if process.wait(timeout=5):
            raise AssertionError("reader failed")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        if terminal:
            os.close(sender)
        else:
            process.stdin.close()
        process.stdout.close()


if __name__ == "__main__":
    for terminal in (False, True):
        exercise(sys.argv[1:], terminal)
