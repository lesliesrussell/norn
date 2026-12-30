"""Compute the Norn v1 vendored-package tree digest."""

import hashlib
import os
from pathlib import Path
import stat
import sys


def tree_digest(root):
    digest = hashlib.sha256()

    def visit(directory, depth):
        if depth > 64:
            raise ValueError(f"vendored package directory is too deep: {directory}")
        for path in sorted(directory.iterdir(), key=lambda child: os.fsencode(child.name)):
            info = path.lstat()
            if stat.S_ISDIR(info.st_mode):
                visit(path, depth + 1)
            elif stat.S_ISREG(info.st_mode):
                digest.update(os.fsencode(path.relative_to(root)))
                digest.update(b"\0")
                digest.update(str(info.st_size).encode("ascii"))
                digest.update(b"\0")
                total = 0
                with path.open("rb") as file:
                    while chunk := file.read(65536):
                        digest.update(chunk)
                        total += len(chunk)
                if total != info.st_size:
                    raise ValueError(f"vendored file changed while reading: {path}")
            else:
                raise ValueError(f"expected a plain file or directory: {path}")

    if root.is_symlink() or not root.is_dir():
        raise ValueError(f"expected a vendored package directory: {root}")
    visit(root, 0)
    return digest.hexdigest()


if __name__ == "__main__":
    print(tree_digest(Path(sys.argv[1])))
