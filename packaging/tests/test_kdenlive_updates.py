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
from unittest import mock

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
        # The module's own git calls (merges included) must not see the user's git config either.
        env = mock.patch.dict(os.environ, GIT_ENV)
        env.start()
        self.addCleanup(env.stop)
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


def release(repo: Repo, tag: str, base: str, path: str = None, text: str = None) -> str:
    """A stable bugfix release: one commit on a release branch from `base`, tagged `tag`.
    Returns that commit; the checkout is left where it was."""
    back = repo.git("rev-parse", "--abbrev-ref", "HEAD")
    repo.git("checkout", "-q", "--detach", base)
    commit = repo.commit(f"release {tag}", path, text)
    repo.tag(tag)
    repo.git("checkout", "-q", back)
    return commit


UPDATE_TAGS = ["v26.11.90", "v26.12.0", "v26.12.1", "v26.12.2", "v27.03.80", "v27.03.90", "v27.04.0"]


class PlanTest(unittest.TestCase):
    def test_rp36_bugfix_proposed(self):
        updates = kdenlive_updates.plan_updates("v26.12.0", ["v26.11.90", "v26.12.0", "v26.12.1"])
        self.assertEqual(updates, [kdenlive_updates.Update("26.12", "v26.12.1", False)])
        self.assertEqual(updates[0].branch, "kdenlive-update/26.12")
        self.assertEqual(updates[0].title, "Update Kdenlive to 26.12.1")

    def test_rp37_newest_of_the_line(self):
        updates = kdenlive_updates.plan_updates("v26.12.0", ["v26.12.0", "v26.12.1", "v26.12.2"])
        self.assertEqual(updates, [kdenlive_updates.Update("26.12", "v26.12.2", False)])

    def test_rp38_major_separate(self):
        updates = kdenlive_updates.plan_updates("v26.12.1", UPDATE_TAGS)
        self.assertEqual(
            updates,
            [kdenlive_updates.Update("26.12", "v26.12.2", False), kdenlive_updates.Update("27.04", "v27.04.0", True)],
        )
        self.assertEqual(updates[1].branch, "kdenlive-update/27.04")
        self.assertEqual(updates[1].title, "Major update: Kdenlive 27.04.0")

    def test_rp40_betas_and_dev_ignored(self):
        tags = ["v26.11.90", "v26.12.0", "v27.03.70", "v27.03.80", "v27.03.90"]
        self.assertEqual(kdenlive_updates.plan_updates("v26.12.0", tags), [])
        # Older lines never come back either.
        self.assertEqual(kdenlive_updates.plan_updates("v26.12.0", ["v26.08.3", "v26.12.0"]), [])

    def test_rp46_pr_body_says_merge_commit(self):
        body = kdenlive_updates.pr_body(
            kdenlive_updates.Update("26.12", "v26.12.1", False), "v26.12.0", "https://example.invalid/run/1"
        )
        self.assertIn("Create a merge commit", body)
        self.assertIn("never squash or rebase", body)
        self.assertIn("https://github.com/KDE/kdenlive/compare/v26.12.0...v26.12.1", body)
        self.assertIn("https://example.invalid/run/1", body)
        self.assertIn("Kdenlive 26.12.1", body)


class UpdateRepoTest(TempRepoTest):
    def setUp(self):
        super().setUp()
        fork(self.repo, "master", "v26.12.0")

    def test_rp40_plan_on_a_repository_with_betas(self):
        code, out = run_cli(self.repo, "plan", "--json")
        self.assertEqual((code, out.strip()), (0, "[]"))

    def test_rp41_pending_reports(self):
        release(self.repo, "v26.12.1", "v26.12.0")
        code, out = run_cli(self.repo, "pending")
        self.assertEqual(code, 0)
        self.assertIn("Kdenlive 26.12.1 is out; EditSyn is on 26.12.0", out)
        code, out = run_cli(self.repo, "plan", "--json")
        self.assertIn('"branch": "kdenlive-update/26.12"', out)

    def test_rp42_clean_merge_commits(self):
        tagged = release(self.repo, "v26.12.1", "v26.12.0")
        self.assertEqual(kdenlive_updates.merge_release("v26.12.1", self.repo.path), [])
        self.assertEqual(self.repo.git("rev-parse", "HEAD^2"), tagged)
        self.assertEqual(self.repo.git("log", "-1", "--format=%s"), "Merge Kdenlive v26.12.1")
        self.assertEqual(kdenlive_updates.kdenlive_version("HEAD", self.repo.path), "v26.12.1")

    def test_rp37_hand_commits_on_an_update_branch(self):
        # The workflow's own merge never counts; a fix a developer pushed to the branch does,
        # so the next weekly run leaves the branch alone instead of force-pushing over it.
        release(self.repo, "v26.12.1", "v26.12.0")
        self.repo.git("checkout", "-q", "-b", "kdenlive-update/26.12", "master")
        bot = {"GIT_AUTHOR_NAME": "github-actions[bot]", "GIT_AUTHOR_EMAIL": kdenlive_updates.BOT_EMAIL,
               "GIT_COMMITTER_NAME": "github-actions[bot]", "GIT_COMMITTER_EMAIL": kdenlive_updates.BOT_EMAIL}
        with mock.patch.dict(os.environ, bot):
            self.assertEqual(kdenlive_updates.merge_release("v26.12.1", self.repo.path), [])
        branch = "kdenlive-update/26.12"
        self.assertEqual(kdenlive_updates.hand_commits(branch, "master", self.repo.path), [])
        self.assertEqual(run_cli(self.repo, "hand-commits", branch, "--base", "master"), (0, ""))

        fix = self.repo.commit("fix the update's build")
        self.assertEqual(kdenlive_updates.hand_commits(branch, "master", self.repo.path), [fix])
        code, out = run_cli(self.repo, "hand-commits", branch, "--base", "master")
        self.assertEqual(code, 0)
        self.assertIn("fix the update's build", out)
        self.assertNotIn("release v26.12.1", out)  # Kdenlive's own commits are never a developer's

    def test_rp39_conflict_reported(self):
        self.repo.commit("editsyn main", "src/main.cpp", "EditSyn's main\n")
        before = self.repo.git("rev-parse", "HEAD")
        release(self.repo, "v26.12.1", "v26.12.0", "src/main.cpp", "Kdenlive 26.12.1's main\n")
        self.assertEqual(kdenlive_updates.merge_release("v26.12.1", self.repo.path), ["src/main.cpp"])
        self.assertEqual(self.repo.git("rev-parse", "HEAD"), before)
        self.assertTrue((self.repo.path / ".git" / "MERGE_HEAD").exists())
        body = kdenlive_updates.issue_body("v26.12.1", ["src/main.cpp"])
        self.assertIn("Kdenlive 26.12.1", body)
        self.assertIn("src/main.cpp", body)
        self.repo.git("merge", "--abort")
        code, out = run_cli(self.repo, "merge", "v26.12.1")
        self.assertEqual(code, 2)
        self.assertIn("src/main.cpp", out)

    def test_rp43_new_kdenlive_needs_prerelease(self):
        self.assertIsNotNone(kdenlive_updates.needs_prerelease(self.repo.path))  # no EditSyn release yet
        self.repo.tag("editsyn-v0.1.0")
        self.assertIsNone(kdenlive_updates.needs_prerelease(self.repo.path))
        release(self.repo, "v26.12.1", "v26.12.0")
        kdenlive_updates.merge_release("v26.12.1", self.repo.path)
        self.assertEqual(
            kdenlive_updates.needs_prerelease(self.repo.path),
            "EditSyn now carries Kdenlive 26.12.1, which no EditSyn release has carried yet: "
            "run /prerelease first, or say to release anyway.",
        )
        code, _ = run_cli(self.repo, "needs-prerelease")
        self.assertEqual(code, 1)

    def test_rp44_after_rc_no_prerelease_needed(self):
        self.repo.tag("editsyn-v0.1.0")
        release(self.repo, "v26.12.1", "v26.12.0")
        kdenlive_updates.merge_release("v26.12.1", self.repo.path)
        self.repo.tag("editsyn-v0.1.1rc1")
        self.assertIsNone(kdenlive_updates.needs_prerelease(self.repo.path))
        code, _ = run_cli(self.repo, "needs-prerelease")
        self.assertEqual(code, 0)


if __name__ == "__main__":
    unittest.main()
