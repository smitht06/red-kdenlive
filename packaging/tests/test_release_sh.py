# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The release script (packaging/release/release.sh) and the release command skills."""

import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RELEASE = ROOT / "packaging" / "release"
SKILLS = ROOT / ".claude" / "skills"

CMAKE = """cmake_minimum_required(VERSION 3.16)
# EditSyn's own version; packaging/release/release_tools.py set-version rewrites this line.
set(EDITSYN_VERSION "0.1.0")
"""

README = """# EditSyn

## Latest release

<!-- latest-release:start -->
No release yet.
<!-- latest-release:end -->
"""


class ReleaseRepo:
    """A clone of a temp bare "origin", holding the real release.sh and release_tools.py."""

    def __init__(self, base: Path):
        self.env = {
            **os.environ,
            "GIT_CONFIG_GLOBAL": os.devnull,
            "GIT_CONFIG_NOSYSTEM": "1",
            "GIT_AUTHOR_NAME": "Test",
            "GIT_AUTHOR_EMAIL": "test@example.invalid",
            "GIT_COMMITTER_NAME": "Test",
            "GIT_COMMITTER_EMAIL": "test@example.invalid",
            "EDITSYN_RELEASE_SUITE": "true",
            "EDITSYN_CRAFTENV": os.devnull,
            "PYTHON": sys.executable,
        }
        self.origin = base / "origin.git"
        self.path = base / "work"
        subprocess.run(["git", "init", "-q", "--bare", "-b", "master", str(self.origin)], env=self.env, check=True)
        subprocess.run(["git", "clone", "-q", str(self.origin), str(self.path)], env=self.env, check=True,
                       capture_output=True)
        self.git("checkout", "-q", "-B", "master")
        (self.path / "CMakeLists.txt").write_text(CMAKE)
        (self.path / "README.md").write_text(README)
        (self.path / "src").mkdir()
        (self.path / "src" / "x.cpp").write_text("int x;\n")
        (self.path / "packaging" / "release").mkdir(parents=True)
        for name in ("release.sh", "release_tools.py"):
            shutil.copy2(RELEASE / name, self.path / "packaging" / "release" / name)
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "start")
        self.git("push", "-q", "origin", "master")

    def git(self, *args: str) -> str:
        return subprocess.run(["git", *args], cwd=self.path, env=self.env, check=True, capture_output=True,
                              text=True).stdout.strip()

    def origin_refs(self) -> str:
        return subprocess.run(["git", "ls-remote", str(self.origin)], env=self.env, check=True,
                              capture_output=True, text=True).stdout

    def release_sh(self, *args: str, **env: str) -> subprocess.CompletedProcess:
        return subprocess.run(["bash", "packaging/release/release.sh", *args], cwd=self.path,
                              env={**self.env, **env}, capture_output=True, text=True)

    def tools(self, *args: str) -> None:
        subprocess.run([sys.executable, "packaging/release/release_tools.py", *args], cwd=self.path,
                       env=self.env, check=True, capture_output=True)


class ReleaseShTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.repo = ReleaseRepo(Path(self._tmp.name))
        self.head = self.repo.git("rev-parse", "HEAD")

    def tearDown(self):
        self._tmp.cleanup()

    def test_check_passes_on_a_clean_master(self):
        result = self.repo.release_sh("check")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_rp18_uncommitted_changes_stop(self):
        (self.repo.path / "src" / "x.cpp").write_text("int x = 1;\n")
        result = self.repo.release_sh("check")
        self.assertEqual(result.returncode, 1)
        self.assertIn("src/x.cpp", result.stdout + result.stderr)
        self.assertEqual(self.repo.git("rev-parse", "HEAD"), self.head)

    def test_rp19_failing_suite_stops(self):
        refs = self.repo.origin_refs()
        result = self.repo.release_sh("check", EDITSYN_RELEASE_SUITE="false")
        self.assertEqual(result.returncode, 1)
        self.assertIn("test suite", result.stdout + result.stderr)
        self.assertEqual(self.repo.git("rev-parse", "HEAD"), self.head)
        self.assertEqual(self.repo.git("tag", "--list"), "")
        self.assertEqual(self.repo.origin_refs(), refs)

    def test_check_stops_when_origin_has_other_commits(self):
        other = Path(self._tmp.name) / "other"
        subprocess.run(["git", "clone", "-q", str(self.repo.origin), str(other)], env=self.repo.env, check=True,
                       capture_output=True)
        (other / "web.txt").write_text("edited on github.com\n")
        for args in (["add", "-A"], ["commit", "-q", "-m", "web edit"], ["push", "-q", "origin", "master"]):
            subprocess.run(["git", *args], cwd=other, env=self.repo.env, check=True, capture_output=True)
        result = self.repo.release_sh("check")
        self.assertEqual(result.returncode, 1)
        self.assertIn("origin/master has commits", result.stdout + result.stderr)

    def test_rp21_nothing_leaves_before_publish(self):
        refs = self.repo.origin_refs()
        notes = Path(self._tmp.name) / "notes.md"
        notes.write_text("- Edit a whole sequence by its text\n")
        self.repo.tools("set-version", "0.1.1")
        self.repo.tools("set-notes", "0.1.1", str(notes))
        self.assertEqual(self.repo.origin_refs(), refs)
        self.assertIn('set(EDITSYN_VERSION "0.1.1")', (self.repo.path / "CMakeLists.txt").read_text())
        self.assertIn("Edit a whole sequence", (self.repo.path / "README.md").read_text())
        self.assertEqual(self.repo.git("rev-parse", "HEAD"), self.head)

    def test_rp22_release_commit_holds_only_the_release(self):
        (self.repo.path / "crash logs").mkdir()
        (self.repo.path / "crash logs" / "x.txt").write_text("a crash\n")
        notes = Path(self._tmp.name) / "notes.md"
        notes.write_text("- Edit a whole sequence by its text\n")
        self.repo.tools("set-version", "0.1.1")
        self.repo.tools("set-notes", "0.1.1", str(notes))
        result = self.repo.release_sh("publish", "0.1.1", "release editsyn-v0.1.1: edit sequences by text")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        changed = self.repo.git("diff-tree", "--no-commit-id", "--name-only", "-r", "HEAD").split()
        self.assertEqual(sorted(changed), ["CMakeLists.txt", "README.md"])
        self.assertEqual(self.repo.git("rev-parse", "HEAD^"), self.head)
        self.assertIn("crash logs/x.txt", self.repo.git("ls-files", "--others", "--exclude-standard"))
        self.assertEqual(self.repo.git("ls-files", "--", "crash logs"), "")
        head = self.repo.git("rev-parse", "HEAD")
        refs = self.repo.origin_refs()
        self.assertIn(f"{head}\trefs/heads/master", refs)
        self.assertIn("refs/tags/editsyn-v0.1.1", refs)
        self.assertEqual(self.repo.git("rev-parse", "editsyn-v0.1.1^{commit}"), head)

    def test_rp22_publish_commits_inside_a_real_craft_environment(self):
        # Like ~/CraftRoot/craft/craftenv.sh: reads variables that may be unset, changes
        # directory, and exports what the pre-commit hook needs (git-clang-format's PATH).
        craftenv = Path(self._tmp.name) / "craftenv.sh"
        craftenv.write_text(
            'if [ -n "$CRAFT_PYTHON_BIN" ]; then echo "user python"; fi\n'
            'echo "Using Python: stub"\n'
            'export PS1="(craft) $PS1"\n'
            "cd /\n"
            "export EDITSYN_STUB_CRAFT=1\n"
        )
        hook = self.repo.path / ".git" / "hooks" / "pre-commit"
        hook.write_text('#!/bin/sh\n[ "$EDITSYN_STUB_CRAFT" = 1 ] || { echo "hook: not in the Craft env" >&2; exit 1; }\n')
        hook.chmod(0o755)
        env = {k: v for k, v in self.repo.env.items() if k not in ("CRAFT_PYTHON_BIN", "PS1")}
        self.repo.tools("set-version", "0.1.1")
        result = subprocess.run(["bash", "packaging/release/release.sh", "publish", "0.1.1", "release editsyn-v0.1.1"],
                                cwd=self.repo.path, env={**env, "EDITSYN_CRAFTENV": str(craftenv)},
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.repo.git("log", "-1", "--format=%s"), "release editsyn-v0.1.1")
        self.assertIn("refs/tags/editsyn-v0.1.1", self.repo.origin_refs())

    def test_publish_refuses_other_changes(self):
        self.repo.tools("set-version", "0.1.1")
        (self.repo.path / "src" / "x.cpp").write_text("int x = 2;\n")
        result = self.repo.release_sh("publish", "0.1.1", "release editsyn-v0.1.1")
        self.assertEqual(result.returncode, 1)
        self.assertIn("src/x.cpp", result.stdout + result.stderr)
        self.assertEqual(self.repo.git("rev-parse", "HEAD"), self.head)
        self.assertEqual(self.repo.git("tag", "--list"), "")

    def test_publish_refuses_a_version_that_is_not_set(self):
        result = self.repo.release_sh("publish", "0.1.1", "release editsyn-v0.1.1")
        self.assertEqual(result.returncode, 1)
        self.assertIn("0.1.0", result.stdout + result.stderr)
        self.assertEqual(self.repo.git("rev-parse", "HEAD"), self.head)

    def test_publish_resumes_after_a_failed_push(self):
        self.repo.tools("set-version", "0.1.1")
        self.repo.git("commit", "-q", "-m", "release editsyn-v0.1.1", "--", "CMakeLists.txt")
        result = self.repo.release_sh("publish", "0.1.1")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("resuming", result.stdout)
        self.assertIn("refs/tags/editsyn-v0.1.1", self.repo.origin_refs())


class SkillTest(unittest.TestCase):
    def test_skills_wire_kdenlive_checks(self):
        release = (SKILLS / "release" / "SKILL.md").read_text(encoding="utf-8")
        prerelease = (SKILLS / "prerelease" / "SKILL.md").read_text(encoding="utf-8")
        for command in ("kdenlive_updates.py pending", "kdenlive_updates.py merge", "kdenlive_updates.py needs-prerelease"):
            self.assertIn(command, release)
        self.assertIn("kdenlive_updates.py pending", prerelease)
        self.assertIn("kdenlive_updates.py merge", prerelease)
        self.assertNotIn("needs-prerelease", prerelease)

    def test_skills_never_add_everything(self):
        for name in ("release", "prerelease", "release-notes"):
            text = (SKILLS / name / "SKILL.md").read_text(encoding="utf-8")
            self.assertNotIn("git add -A", text.replace("never `git add -A`", ""), name)
        for name in ("release", "prerelease"):
            text = (SKILLS / name / "SKILL.md").read_text(encoding="utf-8")
            self.assertIn("packaging/release/release.sh check", text, name)
            self.assertIn("packaging/release/release.sh publish", text, name)


if __name__ == "__main__":
    unittest.main()
