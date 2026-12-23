#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""Write a flat, unsigned APT index for one .deb: Packages, Packages.gz and Release under
OUT_DIR/dists/stable. FILENAME is the .deb's path inside the published tree (apt prepends
the base URI); a CONTROL_FILE stands in for `dpkg-deb -f` where dpkg-deb is missing. The CI
signs Release afterwards. Not apt-ftparchive: on ubuntu-24.04 it silently indexed nothing
and published an empty (but validly signed) Release file. Ported from red-chattersyn's
scripts/gen_apt_index.py. Standard library only.

    gen_apt_index.py DEB FILENAME OUT_DIR [CONTROL_FILE]
"""

from __future__ import annotations

import gzip
import hashlib
import os
import subprocess
import sys
import time


def main(argv: list[str] | None = None) -> int:
    """Command-line entry point; returns the exit code."""
    args = sys.argv[1:] if argv is None else argv
    if not 3 <= len(args) <= 4:
        print(__doc__, file=sys.stderr)
        return 2
    deb, filename, out_dir = args[:3]
    control_file = args[3] if len(args) == 4 else None

    arch_dir = os.path.join(out_dir, "dists", "stable", "main", "binary-amd64")
    os.makedirs(arch_dir, exist_ok=True)

    size = os.path.getsize(deb)
    with open(deb, "rb") as fh:
        sha = hashlib.sha256(fh.read()).hexdigest()
    if control_file:
        with open(control_file, encoding="utf-8") as fh:
            control = fh.read()
    else:
        control = subprocess.check_output(["dpkg-deb", "-f", deb]).decode()
    if not control.endswith("\n"):
        control += "\n"

    packages_path = os.path.join(arch_dir, "Packages")
    with open(packages_path, "w", encoding="utf-8") as fh:
        fh.write(f"{control}Filename: {filename}\nSize: {size}\nSHA256: {sha}\n")
    with open(packages_path, "rb") as src, gzip.GzipFile(filename=packages_path + ".gz", mode="wb", mtime=0) as dst:
        dst.write(src.read())

    # Index files listed in Release, paths relative to the tree root.
    tree = os.path.join(out_dir, "dists", "stable")
    indexes = ["main/binary-amd64/Packages", "main/binary-amd64/Packages.gz"]
    sections = {
        "MD5Sum": hashlib.md5,
        "SHA1": hashlib.sha1,
        "SHA256": hashlib.sha256,
        "SHA512": hashlib.sha512,
    }
    lines = [
        "Origin: EditSyn",
        "Label: EditSyn",
        "Suite: stable",
        "Codename: stable",
        "Date: " + time.strftime("%a, %d %b %Y %H:%M:%S UTC", time.gmtime()),
        "Architectures: amd64",
        "Components: main",
        "Description: EditSyn APT repository",
    ]
    for name, algo in sections.items():
        lines.append(name + ":")
        for rel in indexes:
            with open(os.path.join(tree, rel), "rb") as fh:
                digest = algo(fh.read()).hexdigest()
            lines.append(f" {digest} {os.path.getsize(os.path.join(tree, rel)):>16} {rel}")
    with open(os.path.join(tree, "Release"), "w", encoding="utf-8") as fh:
        fh.write("\n".join(lines) + "\n")
    print(f"indexed {filename} ({size} bytes) into {out_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
