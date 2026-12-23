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
    release_tools.py watch editsyn-vX.Y.Z                 # follow the tag's CI run: 0 success, 1 failure, 3 timeout
    release_tools.py verify X.Y.Z[rcN]                    # check the GitHub release, the cask and the apt index
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Callable

ROOT = Path(__file__).resolve().parents[2]
CMAKELISTS = ROOT / "CMakeLists.txt"
README = ROOT / "README.md"

# EditSyn's release tags. The repository also carries KDE's own v* tags (v0.2.2 ... v26.12.0),
# so EditSyn's need a prefix of their own (D20).
TAG_PREFIX = "editsyn-v"
# The first release when no stable tag exists yet.
FIRST_VERSION = "0.1.0"
REPO_API = "https://api.github.com/repos/smitht06/red-kdenlive"
APT_PACKAGES = "https://editsyn-apt.pages.dev/dists/stable/main/binary-amd64/Packages"
CASK = "https://raw.githubusercontent.com/smitht06/homebrew-editsyn/main/Casks/editsyn.rb"
# Tag pushes only: the weekly Kdenlive update runs are schedule or workflow_dispatch events.
RUNS = f"{REPO_API}/actions/runs?event=push&per_page=20"
EXPECTED_ASSETS = ("macos-arm64.dmg", "linux-x86_64.deb")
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


# -- GitHub Actions -------------------------------------------------------------------


def http_get(url: str) -> bytes:
    """GET a URL, with GITHUB_TOKEN if set (raises the anonymous API's 60 requests an hour)."""
    headers = {"User-Agent": "editsyn-release-tools", "Accept": "application/vnd.github+json"}
    token = os.environ.get("GITHUB_TOKEN")
    if token and url.startswith("https://api.github.com/"):
        headers["Authorization"] = f"Bearer {token}"
    with urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=30) as resp:
        return resp.read()


def get_json(url: str):
    """GET a URL as JSON."""
    return json.loads(http_get(url))


def get_text(url: str) -> str:
    """GET a URL as text."""
    return http_get(url).decode()


def find_tag_run(runs: list, tag: str) -> dict | None:
    """Newest push-triggered run for `tag` (a tag push's head_branch is the tag)."""
    for run in runs:
        if run.get("head_branch") == tag and run.get("event") == "push":
            return run
    return None


def run_outcome(run: dict) -> str:
    """'pending' until the run completes, then 'success' or 'failure'."""
    if run.get("status") != "completed":
        return "pending"
    return "success" if run.get("conclusion") == "success" else "failure"


def job_lines(jobs: list) -> list[str]:
    """One line per job: its conclusion once it has one, otherwise its status."""
    return [f"  {job.get('name', '?')}: {job.get('conclusion') or job.get('status') or '?'}" for job in jobs]


def watch(tag: str, *, interval: float = 180, timeout: float = 4 * 3600,
          fetch: Callable[[str], object] = get_json,
          sleep: Callable[[float], None] = time.sleep,
          clock: Callable[[], float] = time.monotonic,
          out=print) -> int:
    """Follow a tag's CI run until it ends; 0 success, 1 failure, 3 timeout. Prints only when
    something changed."""
    deadline = clock() + timeout
    last = None
    while True:
        try:
            run = find_tag_run(fetch(RUNS)["workflow_runs"], tag)
            if run is None:
                lines = [f"{tag}: no CI run yet (waiting for GitHub to start it)"]
            else:
                jobs = fetch(f"{REPO_API}/actions/runs/{run['id']}/jobs")["jobs"]
                lines = [f"{tag}: run {run['id']} {run_outcome(run)} — {run.get('html_url', '')}"]
                lines += job_lines(jobs)
        except (urllib.error.URLError, OSError, KeyError, ValueError) as exc:
            run, lines = None, [f"{tag}: GitHub API error ({exc}); retrying"]
        if lines != last:
            out("\n".join(lines))
            last = lines
        if run is not None and run_outcome(run) != "pending":
            return 0 if run_outcome(run) == "success" else 1
        if clock() >= deadline:
            out(f"{tag}: timed out waiting for CI")
            return 3
        sleep(interval)


# -- published packages -----------------------------------------------------------------


def apt_version(packages: str) -> str | None:
    """The editsyn version in an APT Packages file, or None."""
    for stanza in packages.split("\n\n"):
        fields = dict(line.split(": ", 1) for line in stanza.splitlines() if ": " in line)
        if fields.get("Package") == "editsyn":
            return fields.get("Version")
    return None


def cask_version(cask: str) -> str | None:
    """The version in a Homebrew cask, or None."""
    match = re.search(r'^\s*version\s+"([^"]+)"', cask, re.M)
    return match[1] if match else None


def missing_assets(release: dict, version: str) -> list[str]:
    """The expected package files the GitHub release lacks."""
    names = {asset.get("name") for asset in release.get("assets", [])}
    return [name for name in (f"editsyn-{version}-{suffix}" for suffix in EXPECTED_ASSETS) if name not in names]


def verify(version: str, *, fetch_json: Callable[[str], object] = get_json,
           fetch_text: Callable[[str], str] = get_text) -> list[str]:
    """Problems found (empty = the release is fully published). A release candidate is a
    GitHub pre-release only, so for one only the GitHub release is checked."""
    problems: list[str] = []
    prerelease = is_prerelease(version)
    tag = f"{TAG_PREFIX}{version}"
    try:
        release = fetch_json(f"{REPO_API}/releases/tags/{tag}")
        missing = missing_assets(release, version)
        if missing:
            problems.append(f"GitHub release {tag} is missing: {', '.join(missing)}")
        if bool(release.get("prerelease")) != prerelease:
            want = "marked" if prerelease else "not marked"
            problems.append(f"GitHub release {tag} should be {want} as a pre-release")
    except (urllib.error.URLError, OSError, ValueError) as exc:
        problems.append(f"GitHub release {tag} not found ({exc})")
    if prerelease:
        return problems
    for label, url, parse, expected in (
            ("APT index", APT_PACKAGES, apt_version, debian_version(version)),
            ("Homebrew cask", CASK, cask_version, version)):
        try:
            found = parse(fetch_text(url))
        except (urllib.error.URLError, OSError, ValueError) as exc:
            problems.append(f"{label}: fetch failed ({exc})")
            continue
        if found != expected:
            problems.append(f"{label} is at {found or 'unknown'}, expected {expected}")
    return problems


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
    sub.add_parser("watch").add_argument("tag")
    sub.add_parser("verify").add_argument("version")
    args = parser.parse_args(argv)

    if args.cmd == "watch":
        return watch(args.tag)
    if args.cmd == "verify":
        problems = verify(args.version.removeprefix(TAG_PREFIX))
        for problem in problems:
            print(problem)
        if not problems:
            print(f"{TAG_PREFIX}{args.version.removeprefix(TAG_PREFIX)} is fully published")
        return 1 if problems else 0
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
