#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""Generate the Homebrew cask and its README for one EditSyn release from the template in
packaging/homebrew/. The sha256 must hash the remote release asset brew downloads, never a
local rebuild (rebuilds aren't byte-identical). Ported from red-chattersyn's
scripts/gen_cask.py. Standard library only.

    gen_cask.py VERSION SHA256 OUT_DIR
"""

from __future__ import annotations

import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TEMPLATE_DIR = ROOT / "packaging" / "homebrew"


def generate(version: str, sha256: str, out_dir: Path) -> None:
    """Write Casks/editsyn.rb and README.md for this version under OUT_DIR."""
    if not re.fullmatch(r"[0-9a-f]{64}", sha256, re.IGNORECASE):
        raise ValueError(f"invalid sha256: {sha256!r}")
    template = (TEMPLATE_DIR / "Casks" / "editsyn.rb").read_text()
    cask = template.replace("__VERSION__", version).replace("__SHA256__", sha256)
    if "__" in cask:
        raise ValueError("template placeholders remain after substitution")
    casks_dir = out_dir / "Casks"
    casks_dir.mkdir(parents=True, exist_ok=True)
    (casks_dir / "editsyn.rb").write_text(cask)
    shutil.copy2(TEMPLATE_DIR / "README.md", out_dir / "README.md")


def main(argv: list[str] | None = None) -> int:
    """Command-line entry point; returns the exit code."""
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        generate(args[0], args[1], Path(args[2]))
    except ValueError as exc:
        print(exc, file=sys.stderr)
        return 1
    print(f"generated cask {args[0]} into {args[2]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
