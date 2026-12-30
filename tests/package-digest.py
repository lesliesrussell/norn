"""Compute the v1 vendored-package tree digest for test fixtures."""

import hashlib
import os
from pathlib import Path
import sys


def tree_digest(root):
    digest = hashlib.sha256()

    def visit(directory):
        for path in sorted(directory.iterdir(), key=lambda child: os.fsencode(child.name)):
            if path.is_symlink():
                raise ValueError(f"symbolic link in fixture: {path}")
            if path.is_dir():
                visit(path)
            else:
                contents = path.read_bytes()
                digest.update(os.fsencode(path.relative_to(root)))
                digest.update(b"\0")
                digest.update(str(len(contents)).encode("ascii"))
                digest.update(b"\0")
                digest.update(contents)

    visit(root)
    return digest.hexdigest()


if __name__ == "__main__":
    print(tree_digest(Path(sys.argv[1])))
