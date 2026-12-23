#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""Release helpers for the /release, /prerelease and /release-notes commands.
Ported from red-chattersyn's scripts/release_tools.py. Standard library only.

Usage::

    release_tools.py next-version [patch|minor|major]     # last stable editsyn-v* tag, bumped (editsyn-v0.1.0 when none)
    release_tools.py next-prerelease [patch|minor|major]  # next editsyn-vX.Y.ZrcN
    release_tools.py current-version                      # EDITSYN_VERSION in CMakeLists.txt
    release_tools.py set-version X.Y.Z[rcN]               # rewrite EDITSYN_VERSION in CMakeLists.txt
    release_tools.py set-notes X.Y.Z NOTES_FILE           # put the notes in the README's "Latest release" block
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CMAKELISTS = ROOT / "CMakeLists.txt"
README = ROOT / "README.md"

# EditSyn's release tags. The repository also carries KDE's own v* tags (v0.2.2 ... v26.12.0),
# so EditSyn's need a prefix of their own (D20).
TAG_PREFIX = "editsyn-v"
# The first release when no stable tag exists yet.
FIRST_VERSION = "0.1.0"
NOTES_START = "<!-- latest-release:start -->"
NOTES_END = "<!-- latest-release:end -->"

_VERSION_RE = re.compile(r"(?:editsyn-v)?(\d+)\.(\d+)\.(\d+)")
_PRERELEASE_RE = re.compile(r"(\d+\.\d+\.\d+)rc(\d+)")
_STABLE_TAG_RE = re.compile(r"editsyn-v(\d+\.\d+\.\d+)")
_RC_TAG_RE = re.compile(r"editsyn-v(\d+\.\d+\.\d+)rc(\d+)")
# The line task 1.1 put in CMakeLists.txt; set-version rewrites only this line.
_CMAKE_RE = re.compile(r'^set\(EDITSYN_VERSION "([^"]*)"\)$', re.M)


# -- versions ------------------------------------------------------------------------


def parse_version(text: str) -> tuple[int, int, int]:
    """(major, minor, patch) from X.Y.Z or editsyn-vX.Y.Z."""
    match = _VERSION_RE.fullmatch(text.strip())
    if match is None:
        raise ValueError(f"not a version: {text!r} (expected X.Y.Z or editsyn-vX.Y.Z)")
    return int(match[1]), int(match[2]), int(match[3])


def bump(version: str, part: str = "patch") -> str:
    """'0.6.0' -> '0.6.1' (patch) / '0.7.0' (minor) / '1.0.0' (major)."""
    major, minor, patch = parse_version(version)
    if part == "patch":
        return f"{major}.{minor}.{patch + 1}"
    if part == "minor":
        return f"{major}.{minor + 1}.0"
    if part == "major":
        return f"{major + 1}.0.0"
    raise ValueError(f"unknown bump part: {part!r}")


def latest_tag(tags: list[str]) -> str | None:
    """Highest editsyn-vX.Y.Z tag by version order (ignores release candidates, KDE's v* tags
    and anything else)."""
    versions = [tag for tag in tags if _STABLE_TAG_RE.fullmatch(tag)]
    return max(versions, key=parse_version, default=None)


def is_prerelease(version: str) -> bool:
    """Whether a version is a release candidate (X.Y.ZrcN)."""
    return _PRERELEASE_RE.fullmatch(version.strip()) is not None


def _next_base(tags: list[str], part: str) -> str:
    """The next stable version: the last stable tag bumped by `part`, or 0.1.0 when there is none."""
    last = latest_tag(tags)
    if last is None:
        if part not in ("patch", "minor", "major"):
            raise ValueError(f"unknown bump part: {part!r}")
        return FIRST_VERSION
    return bump(last, part)


def next_version(tags: list[str], part: str = "patch") -> str:
    """'editsyn-vX.Y.Z' for the next stable release."""
    return f"{TAG_PREFIX}{_next_base(tags, part)}"


def next_prerelease(tags: list[str], part: str = "patch") -> str:
    """'editsyn-vX.Y.ZrcN' for the next release: rc1, or one past the highest rc already tagged for it."""
    base = _next_base(tags, part)
    numbers = []
    for tag in tags:
        match = _RC_TAG_RE.fullmatch(tag)
        if match and match[1] == base:
            numbers.append(int(match[2]))
    return f"{TAG_PREFIX}{base}rc{max(numbers, default=0) + 1}"


def debian_version(version: str) -> str:
    """Release candidate to Debian form (0.1.1rc1 -> 0.1.1~rc1), which dpkg sorts before
    0.1.1 so the final release upgrades it. File names keep the rc form."""
    return re.sub(r"(\d)rc(\d+)$", r"\1~rc\2", version)


def _check_version(version: str) -> None:
    if version.startswith(("v", TAG_PREFIX)):
        raise ValueError(f"give the version without the tag prefix: {version!r}")
    if not is_prerelease(version):
        parse_version(version)


def git_tags() -> list[str]:
    """The repository's EditSyn release tags (editsyn-v*)."""
    out = subprocess.run(["git", "tag", "--list", f"{TAG_PREFIX}*"], cwd=ROOT, check=True, capture_output=True, text=True).stdout
    return out.split()


# -- files the release commit changes ------------------------------------------------------


def cmake_version(text: str) -> str:
    """EDITSYN_VERSION from CMakeLists.txt text."""
    matches = _CMAKE_RE.findall(text)
    if len(matches) != 1:
        raise ValueError(f'expected one set(EDITSYN_VERSION "...") line in CMakeLists.txt, found {len(matches)}')
    return matches[0]


def set_cmake_version(text: str, version: str) -> str:
    """CMakeLists.txt text with EDITSYN_VERSION set to `version` (X.Y.Z or X.Y.ZrcN)."""
    _check_version(version)
    cmake_version(text)  # exactly one line, or ValueError
    return _CMAKE_RE.sub(f'set(EDITSYN_VERSION "{version}")', text)


def set_readme_notes(text: str, version: str, notes: str) -> str:
    """README text whose "Latest release" block holds `notes` under a vX.Y.Z heading."""
    start = text.find(NOTES_START)
    end = text.find(NOTES_END)
    if start < 0 or end < start or text.count(NOTES_START) != 1 or text.count(NOTES_END) != 1:
        raise ValueError(f"README.md needs exactly one {NOTES_START} ... {NOTES_END} block")
    block = f"### v{version.removeprefix(TAG_PREFIX).lstrip('v')}\n\n{notes.strip()}"
    return f"{text[:start + len(NOTES_START)]}\n{block}\n{text[end:]}"


# -- command line ---------------------------------------------------------------------


def main(argv: list[str] | None = None) -> int:
    """Command-line entry point; returns the exit code."""
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="cmd", required=True)
    for name in ("next-version", "next-prerelease"):
        sub.add_parser(name).add_argument("part", nargs="?", default="patch", choices=("patch", "minor", "major"))
    sub.add_parser("current-version")
    sv = sub.add_parser("set-version")
    sv.add_argument("version")
    sn = sub.add_parser("set-notes")
    sn.add_argument("version")
    sn.add_argument("notes_file")
    args = parser.parse_args(argv)

    try:
        if args.cmd == "next-version":
            print(next_version(git_tags(), args.part))
        elif args.cmd == "next-prerelease":
            print(next_prerelease(git_tags(), args.part))
        elif args.cmd == "current-version":
            print(cmake_version(CMAKELISTS.read_text(encoding="utf-8")))
        elif args.cmd == "set-version":
            CMAKELISTS.write_text(set_cmake_version(CMAKELISTS.read_text(encoding="utf-8"), args.version), encoding="utf-8")
            print(f"EDITSYN_VERSION is now {args.version}")
        elif args.cmd == "set-notes":
            notes = Path(args.notes_file).read_text(encoding="utf-8")
            README.write_text(set_readme_notes(README.read_text(encoding="utf-8"), args.version, notes), encoding="utf-8")
            print(f"README.md: latest release is now v{args.version.lstrip('v')}")
    except ValueError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
