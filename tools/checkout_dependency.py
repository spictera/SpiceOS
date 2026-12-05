#!/usr/bin/env python3
"""Stage a pinned Git checkout when its destination is missing."""

import argparse
import errno
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


def checkout(destination, url, revision, prepare=None):
    if destination.exists() or destination.is_symlink():
        return
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=f".{destination.name}-", dir=destination.parent) as temp:
        tree = Path(temp) / "source"

        def git(*args):
            subprocess.run(["git", "-C", str(tree), *args], check=True)

        tree.mkdir()
        git("init", "--quiet")
        git("remote", "add", "origin", url)
        git("fetch", "--depth=1", "origin", revision)
        git("checkout", "--quiet", "--detach", "FETCH_HEAD")
        if prepare:
            prepare(tree)
        try:
            tree.rename(destination)
        except OSError as error:
            if error.errno not in (errno.EEXIST, errno.ENOTEMPTY) or not destination.is_dir():
                raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    parser.add_argument("url")
    parser.add_argument("revision")
    parser.add_argument("--patch", type=Path)
    args = parser.parse_args()

    def prepare(tree):
        subprocess.run(["git", "-C", str(tree), "apply", str(args.patch.resolve())], check=True)

    checkout(args.destination, args.url, args.revision, prepare if args.patch else None)


if __name__ == "__main__":
    main()
