# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""Stable Kdenlive base and Kdenlive updates (packaging/release/kdenlive_updates.py)."""

import contextlib
import io
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "release"))

import kdenlive_updates  # noqa: E402

# A repository of its own, untouched by the user's git configuration.
GIT_ENV = {
    **os.environ,
    "GIT_CONFIG_GLOBAL": os.devnull,
    "GIT_CONFIG_NOSYSTEM": "1",
    "GIT_AUTHOR_NAME": "Test",
    "GIT_AUTHOR_EMAIL": "test@example.invalid",
    "GIT_COMMITTER_NAME": "Test",
    "GIT_COMMITTER_EMAIL": "test@example.invalid",
}


class Repo:
    """A temp repository shaped like the fork: a Kdenlive line with tags and development commits,
    and EditSyn branches on top of it."""

    def __init__(self, path: Path):
        self.path = path
        self.git("init", "-q", "-b", "main")

    def git(self, *args: str) -> str:
        return subprocess.run(
            ["git", *args], cwd=self.path, env=GIT_ENV, check=True, capture_output=True, text=True
        ).stdout.strip()

    def commit(self, name: str, path: str = None, text: str = None) -> str:
        file = self.path / (path or f"{name}.txt")
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text(text if text is not None else f"{name}\n")
        self.git("add", "-A")
        self.git("commit", "-q", "-m", name)
        return self.git("rev-parse", "HEAD")

    def tag(self, name: str, rev: str = "HEAD") -> None:
        self.git("tag", "-a", "-m", name, name, rev)


def kdenlive_line(repo: Repo) -> dict:
    """upstream: v26.11.90, v26.12.0, then two development commits (the newest tagged as the beta
    v27.03.80) on refs/remotes/upstream/master. Returns the commits by name."""
    c = {}
    c["u1"] = repo.commit("u1")
    repo.tag("v26.11.90")
    c["u2"] = repo.commit("u2")
    repo.tag("v26.12.0")
    c["d1"] = repo.commit("d1")
    c["d2"] = repo.commit("d2")
    repo.tag("v27.03.80")
    repo.git("update-ref", "refs/remotes/upstream/master", c["d2"])
    return c


def fork(repo: Repo, branch: str, base: str, names=("e1", "e2")) -> list:
    repo.git("checkout", "-q", "-b", branch, base)
    return [repo.commit(f"{branch}-{name}") for name in names]


def run_cli(repo: Repo, *args: str) -> tuple[int, str]:
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        code = kdenlive_updates.main(["--repo", str(repo.path), *args])
    return code, out.getvalue()


class TempRepoTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.repo = Repo(Path(self._tmp.name))
        self.c = kdenlive_line(self.repo)

    def tearDown(self):
        self._tmp.cleanup()


class StableTagTest(unittest.TestCase):
    def test_is_stable(self):
        for tag in ("v26.12.0", "v26.12.3", "v27.04.0"):
            self.assertTrue(kdenlive_updates.is_stable(tag), tag)
        for tag in ("v26.11.80", "v26.11.90", "v27.03.70", "editsyn-v0.1.0", "v26.12"):
            self.assertFalse(kdenlive_updates.is_stable(tag), tag)


class StableBaseTest(TempRepoTest):
    def test_rp34_fork_on_the_development_branch(self):
        own = fork(self.repo, "dev-fork", "refs/remotes/upstream/master")
        self.assertEqual(kdenlive_updates.kdenlive_version("HEAD", self.repo.path), "v26.12.0")
        dev = kdenlive_updates.development_commits("HEAD", self.repo.path)
        self.assertEqual(sorted(dev), sorted([self.c["d1"], self.c["d2"]]))
        self.assertFalse(set(own) & set(dev))
        code, out = run_cli(self.repo, "check")
        self.assertEqual(code, 1)
        self.assertIn("2 Kdenlive development commits", out)

    def test_rp34_fork_on_a_stable_release(self):
        fork(self.repo, "stable-fork", "v26.12.0")
        self.assertEqual(kdenlive_updates.development_commits("HEAD", self.repo.path), [])
        code, out = run_cli(self.repo, "check")
        self.assertEqual(code, 0)
        self.assertIn("26.12.0", out)
        code, out = run_cli(self.repo, "kdenlive-version")
        self.assertEqual((code, out.strip()), (0, "26.12.0"))

    def test_rp34_a_beta_never_counts_as_the_version(self):
        with self.assertRaises(ValueError):
            kdenlive_updates.kdenlive_version("v26.11.90", self.repo.path)


if __name__ == "__main__":
    unittest.main()
