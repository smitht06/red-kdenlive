#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""EditSyn follows stable Kdenlive releases only (its release tags, never the development branch
or a release branch between tags). These helpers say which Kdenlive release EditSyn is on, find
newer stable releases, merge one, and tell /release when a new Kdenlive needs a pre-release
first. The weekly kdenlive-update workflow and the /release and /prerelease commands use them.
Standard library only.

Usage::

    kdenlive_updates.py kdenlive-version [REV]   # the newest stable Kdenlive release in REV, e.g. 26.12.0
    kdenlive_updates.py check                    # exit 1 when HEAD holds Kdenlive development commits
    kdenlive_updates.py fetch                    # fetch Kdenlive's release tags
    kdenlive_updates.py pending                  # newer stable Kdenlive releases, one line each
    kdenlive_updates.py plan --json              # the same, for the workflow
    kdenlive_updates.py merge TAG                # merge a release; exit 2 with the files that conflict
    kdenlive_updates.py needs-prerelease         # exit 1 when no EditSyn release carried HEAD's Kdenlive yet
    kdenlive_updates.py pr-body LINE TAG RUN_URL [--from REV]   # the update pull request's description
    kdenlive_updates.py issue-body TAG FILE...                  # the conflict issue's description
    kdenlive_updates.py hand-commits REV --base REV             # REV's commits the workflow didn't make

Every command takes --repo PATH (default: this checkout).
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

from release_tools import TAG_PREFIX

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


# -- updates --------------------------------------------------------------------------


@dataclass(frozen=True)
class Update:
    """A newer stable Kdenlive release for one release line, such as 26.12 or 27.04."""

    line: str  # "26.12"
    tag: str  # "v26.12.1"
    major: bool  # a line newer than EditSyn's own

    @property
    def version(self) -> str:
        return self.tag[1:]

    @property
    def branch(self) -> str:
        return f"kdenlive-update/{self.line}"

    @property
    def title(self) -> str:
        return f"Major update: Kdenlive {self.version}" if self.major else f"Update Kdenlive to {self.version}"


def _line(tag: str) -> str:
    major, minor, _ = _tag_version(tag)
    return f"{major:02d}.{minor:02d}"


def plan_updates(current: str, tags: list[str]) -> list[Update]:
    """For each release line at or above `current`'s, its newest stable tag above `current`.
    Betas, release candidates and older lines never appear. Sorted by line."""
    now = _tag_version(current)
    newest: dict[tuple[int, int], str] = {}
    for tag in tags:
        if not is_stable(tag):
            continue
        version = _tag_version(tag)
        if version[:2] < now[:2] or version <= now:
            continue
        line = version[:2]
        if line not in newest or version > _tag_version(newest[line]):
            newest[line] = tag
    return [Update(_line(newest[line]), newest[line], line != now[:2]) for line in sorted(newest)]


# The identity the kdenlive-update workflow commits its merges as.
BOT_EMAIL = "41898282+github-actions[bot]@users.noreply.github.com"


def hand_commits(rev: str, base: str, repo: Path = ROOT) -> list[str]:
    """Commits of `rev` that neither `base` nor a Kdenlive release tag holds and that the
    kdenlive-update workflow didn't make: a developer's own work on an update branch, which the
    workflow's next force push must not drop. Newest first."""
    out = _git(repo, "log", "--format=%H %ae", rev, "--not", base, "--glob=refs/tags/v*")
    return [sha for sha, email in (line.split(" ", 1) for line in out.splitlines()) if email != BOT_EMAIL]


def merge_release(tag: str, repo: Path = ROOT) -> list[str]:
    """Merge the Kdenlive release `tag` into the checked-out branch with a merge commit.
    Returns [] once it is committed; on conflicts returns the conflicting paths and leaves the
    merge in progress, with nothing committed, for someone to resolve or abort."""
    merge = subprocess.run(
        ["git", "merge", "--no-ff", "-m", f"Merge Kdenlive {tag}", tag], cwd=repo, capture_output=True, text=True
    )
    if merge.returncode == 0:
        return []
    conflicts = [path for path in _git(repo, "diff", "--name-only", "-z", "--diff-filter=U").split("\0") if path]
    if not conflicts:  # it failed before merging anything: a dirty tree, an unknown tag ...
        raise RuntimeError((merge.stderr or merge.stdout).strip())
    return conflicts


def needs_prerelease(repo: Path = ROOT, rev: str = "HEAD") -> str | None:
    """None when an EditSyn release already carried `rev`'s Kdenlive version; otherwise the
    message /release shows before it proposes /prerelease instead."""
    version = kdenlive_version(rev, repo)
    for tag in _git(repo, "tag", "--list", f"{TAG_PREFIX}*").split():
        try:
            if kdenlive_version(tag, repo) == version:
                return None
        except ValueError:
            continue
    return (
        f"EditSyn now carries Kdenlive {version[1:]}, which no EditSyn release has carried yet: "
        "run /prerelease first, or say to release anyway."
    )


def pr_body(update: Update, current: str, run_url: str) -> str:
    """The update pull request's description."""
    kind = " It is a new major version." if update.major else ""
    return (
        f"Kdenlive {update.version} is out, and this pull request merges it into EditSyn "
        f"(now on Kdenlive {current[1:]}).{kind}\n\n"
        f"- Kdenlive's changes: https://github.com/KDE/kdenlive/compare/{current}...{update.tag}\n"
        f"- Build and smoke test of both packages: {run_url}\n\n"
        "Merge with **Create a merge commit**, never squash or rebase: Kdenlive's history must stay intact, "
        "or every later update conflicts.\n\n"
        "Then ship it with `/prerelease` first: a full `/release` asks for a pre-release of a new Kdenlive.\n"
    )


def issue_body(tag: str, conflicts: list[str]) -> str:
    """The description of the issue opened when a Kdenlive release does not merge cleanly."""
    files = "\n".join(f"- `{path}`" for path in conflicts)
    return (
        f"Kdenlive {tag[1:]} does not merge cleanly into master. "
        f"These files conflict with EditSyn's own changes:\n\n{files}\n\n"
        "Run `/prerelease` and accept the merge it offers: Claude proposes a resolution for each file and "
        "commits nothing until you approve. This issue is updated when a newer release of the same line comes out.\n"
    )


# -- command line ---------------------------------------------------------------------


def main(argv: list[str] | None = None) -> int:
    """Command-line entry point; returns the exit code."""
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--repo", type=Path, default=ROOT)
    sub = parser.add_subparsers(dest="cmd", required=True)
    sub.add_parser("kdenlive-version").add_argument("rev", nargs="?", default="HEAD")
    sub.add_parser("check")
    sub.add_parser("fetch")
    sub.add_parser("pending")
    sub.add_parser("plan").add_argument("--json", action="store_true", required=True)
    sub.add_parser("merge").add_argument("tag")
    sub.add_parser("needs-prerelease")
    pb = sub.add_parser("pr-body")
    pb.add_argument("line")
    pb.add_argument("tag")
    pb.add_argument("run_url")
    pb.add_argument("--from", dest="from_rev", default="HEAD", help="the revision EditSyn is on (default HEAD)")
    ib = sub.add_parser("issue-body")
    ib.add_argument("tag")
    ib.add_argument("files", nargs="+")
    hc = sub.add_parser("hand-commits")
    hc.add_argument("rev")
    hc.add_argument("--base", required=True, help="the branch the update merges into, e.g. origin/master")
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
        elif args.cmd == "fetch":
            _git(args.repo, "fetch", "--no-tags", KDENLIVE_GIT, "+refs/tags/v*:refs/tags/v*")
            print(f"Fetched Kdenlive's release tags from {KDENLIVE_GIT}.")
        elif args.cmd in ("pending", "plan"):
            current = kdenlive_version("HEAD", args.repo)
            updates = plan_updates(current, stable_tags(args.repo))
            if args.cmd == "plan":
                print(json.dumps([
                    {"line": u.line, "tag": u.tag, "major": u.major, "branch": u.branch, "title": u.title}
                    for u in updates
                ]))
            elif not updates:
                print(f"EditSyn is on Kdenlive {current[1:]}, the newest stable release.")
            for update in updates if args.cmd == "pending" else []:
                major = " (major)" if update.major else ""
                print(f"Kdenlive {update.version} is out; EditSyn is on {current[1:]}{major}")
        elif args.cmd == "merge":
            conflicts = merge_release(args.tag, args.repo)
            if conflicts:
                print(f"Merging Kdenlive {args.tag} conflicts in:")
                for path in conflicts:
                    print(f"  {path}")
                return 2
            print(f"Merged Kdenlive {args.tag}.")
        elif args.cmd == "needs-prerelease":
            message = needs_prerelease(args.repo)
            if message:
                print(message)
                return 1
            print(f"Kdenlive {kdenlive_version('HEAD', args.repo)[1:]} has already been in an EditSyn release.")
        elif args.cmd == "pr-body":
            current = kdenlive_version(args.from_rev, args.repo)
            print(pr_body(Update(args.line, args.tag, args.line != _line(current)), current, args.run_url), end="")
        elif args.cmd == "issue-body":
            print(issue_body(args.tag, args.files), end="")
        elif args.cmd == "hand-commits":
            for commit in hand_commits(args.rev, args.base, args.repo):
                print(_git(args.repo, "log", "-1", "--format=%h %an: %s", commit).strip())
    except (ValueError, RuntimeError, subprocess.CalledProcessError) as exc:
        detail = getattr(exc, "stderr", None) or exc
        print(f"error: {str(detail).strip()}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
