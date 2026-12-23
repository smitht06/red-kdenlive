#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""EditSyn follows stable Kdenlive releases only (its release tags, never the development branch
or a release branch between tags). These helpers say which Kdenlive release EditSyn is on and
whether any development commit slipped in. Standard library only.

Usage::

    kdenlive_updates.py kdenlive-version [REV]   # the newest stable Kdenlive release in REV, e.g. 26.12.0
    kdenlive_updates.py check                    # exit 1 when HEAD holds Kdenlive development commits

Every command takes --repo PATH (default: this checkout).
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# KDE's GitHub mirror of invent.kde.org/multimedia/kdenlive, the same one the upstream remote uses.
KDENLIVE_GIT = "https://github.com/KDE/kdenlive.git"

# KDE Gear numbers releases YY.MM.Z: 26.12.0, 26.12.1 ... Development builds are .70, betas .80
# and release candidates .90 (v26.11.80, v26.11.90 came before v26.12.0), so Z below 70 is stable.
_KDENLIVE_TAG_RE = re.compile(r"v(\d+)\.(\d+)\.(\d+)")
_FIRST_UNSTABLE_MICRO = 70
# Refs that hold Kdenlive's own commits: the upstream remote's branches and KDE's v* tags.
_KDENLIVE_REFS = ("refs/remotes/upstream/", "refs/tags/v*")


def _git(repo: Path, *args: str) -> str:
    return subprocess.run(["git", *args], cwd=repo, check=True, capture_output=True, text=True).stdout


def _tag_version(tag: str) -> tuple[int, int, int]:
    match = _KDENLIVE_TAG_RE.fullmatch(tag)
    if match is None:
        raise ValueError(f"not a Kdenlive release tag: {tag!r}")
    return int(match[1]), int(match[2]), int(match[3])


def is_stable(tag: str) -> bool:
    """Whether `tag` is a stable Kdenlive release: vYY.MM.Z with Z below 70."""
    match = _KDENLIVE_TAG_RE.fullmatch(tag)
    return match is not None and int(match[3]) < _FIRST_UNSTABLE_MICRO


def stable_tags(repo: Path = ROOT, merged: str | None = None) -> list[str]:
    """The stable Kdenlive tags of the repository (only those reachable from `merged` if given)."""
    args = ["tag", "--list", "v*"] + (["--merged", merged] if merged else [])
    return [tag for tag in _git(repo, *args).split() if is_stable(tag)]


def kdenlive_version(rev: str = "HEAD", repo: Path = ROOT) -> str:
    """The newest stable Kdenlive tag that is an ancestor of `rev`, such as 'v26.12.0'."""
    tags = stable_tags(repo, merged=rev)
    if not tags:
        raise ValueError(f"{rev} holds no stable Kdenlive release")
    return max(tags, key=_tag_version)


def development_commits(rev: str = "HEAD", repo: Path = ROOT) -> list[str]:
    """Commits of `rev` that Kdenlive's refs hold and no stable Kdenlive tag holds: development
    or release-branch commits that EditSyn should not carry. Newest first."""
    stable = stable_tags(repo)
    kdenlive_refs = _git(repo, "for-each-ref", "--format=%(refname)", *_KDENLIVE_REFS).split()
    if not kdenlive_refs:
        return []
    not_stable = ["--not", *stable] if stable else []
    unreleased = set(_git(repo, "rev-list", *kdenlive_refs, *not_stable).split())
    return [c for c in _git(repo, "rev-list", rev, *not_stable).split() if c in unreleased]


# -- command line ---------------------------------------------------------------------


def main(argv: list[str] | None = None) -> int:
    """Command-line entry point; returns the exit code."""
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--repo", type=Path, default=ROOT)
    sub = parser.add_subparsers(dest="cmd", required=True)
    sub.add_parser("kdenlive-version").add_argument("rev", nargs="?", default="HEAD")
    sub.add_parser("check")
    args = parser.parse_args(argv)

    try:
        if args.cmd == "kdenlive-version":
            print(kdenlive_version(args.rev, args.repo)[1:])
        elif args.cmd == "check":
            dev = development_commits("HEAD", args.repo)
            if dev:
                print(f"{len(dev)} Kdenlive development commits that no stable Kdenlive release holds:")
                for commit in dev[:10]:
                    print("  " + _git(args.repo, "log", "-1", "--format=%h %cs %s", commit).strip())
                if len(dev) > 10:
                    print(f"  ... and {len(dev) - 10} more")
                return 1
            print(f"EditSyn is on stable Kdenlive {kdenlive_version('HEAD', args.repo)[1:]}, with no development commits.")
    except (ValueError, subprocess.CalledProcessError) as exc:
        detail = getattr(exc, "stderr", None) or exc
        print(f"error: {str(detail).strip()}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
