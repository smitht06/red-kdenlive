# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""Where the CI's Craft builds download from. KDE's own servers (invent.kde.org and its image
registry) refuse GitHub's runners, so Craft and its blueprints come from KDE's GitHub mirror
and KDE's craft-ci settings live in packaging/craft/CraftConfig.ini."""

import configparser
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CI = ROOT / "packaging" / "ci"
CONFIG = ROOT / "packaging" / "craft" / "CraftConfig.ini"
SCRIPTS = [CI / "build-macos.sh", CI / "build-linux.sh"]


def git_redirect(script: str) -> dict:
    return dict(re.findall(r"^export (GIT_CONFIG_(?:COUNT|KEY_0|VALUE_0))=(\S+)$", script, re.M))


class CraftConfigTest(unittest.TestCase):
    def test_follows_kde_through_github(self):
        config = configparser.ConfigParser(interpolation=None)
        config.optionxform = str
        config.read(CONFIG)
        self.assertEqual(config["General"]["CraftUrl"], "https://github.com/KDE/craft.git")
        self.assertEqual(config["General"]["Branch"], "master")
        self.assertEqual(config["GeneralSettings"]["Packager/RepositoryUrl"], "https://files.kde.org/craft/Qt6/")
        self.assertEqual(config["linux-64-gcc"]["General/ABI"], "linux-gcc-x86_64")
        self.assertEqual(config["macos-arm-clang"]["General/ABI"], "macos-clang-arm64")
        self.assertEqual(config["BlueprintSettings"]["libs/qt.qtMajorVersion"], "6")
        lines = [line for line in CONFIG.read_text().splitlines() if not line.lstrip().startswith("#")]
        self.assertNotIn("invent.kde.org", "\n".join(lines))

    def test_scripts_use_it_and_the_mirror(self):
        for script in SCRIPTS:
            text = script.read_text()
            self.assertIn('--config "$SRC/packaging/craft/CraftConfig.ini"', text, script.name)
            self.assertNotIn("craft-ci", re.sub(r"#.*", "", text), script.name)
            self.assertEqual(git_redirect(text), {
                "GIT_CONFIG_COUNT": "1",
                "GIT_CONFIG_KEY_0": "url.https://github.com/KDE/.insteadOf",
                "GIT_CONFIG_VALUE_0": "https://invent.kde.org/packaging/",
            }, script.name)

    def test_git_takes_kde_packaging_repos_from_the_mirror(self):
        env = {**os.environ, **git_redirect(SCRIPTS[0].read_text()), "GIT_CONFIG_GLOBAL": os.devnull,
               "GIT_CONFIG_NOSYSTEM": "1"}
        for name in ("craft", "craft-blueprints-kde", "craftmaster"):
            url = subprocess.run(["git", "ls-remote", "--get-url", f"https://invent.kde.org/packaging/{name}.git"],
                                 env=env, capture_output=True, text=True, check=True).stdout.strip()
            self.assertEqual(url, f"https://github.com/KDE/{name}.git")


class LinuxPackageTest(unittest.TestCase):
    def test_appstream_check_skips_links(self):
        """appimagetool checks the AppStream metadata with appstreamcli, which by default fetches
        every link in it; invent.kde.org answers GitHub's runners 403, so the package step failed
        (run 51398201823). AS_VALIDATE_NONET (appstream 0.16.1, AlmaLinux 9's) skips only the
        link checks."""
        text = SCRIPTS[1].read_text()
        export = re.search(r"^export AS_VALIDATE_NONET=1$", text, re.M)
        self.assertIsNotNone(export, "build-linux.sh does not export AS_VALIDATE_NONET=1")
        self.assertLess(export.start(), text.index("craftmaster -c --package"))


class CheckSourcesTest(unittest.TestCase):
    def run_check(self, refuse: str = "") -> subprocess.CompletedProcess:
        with tempfile.TemporaryDirectory() as tmp:
            curl = Path(tmp) / "curl"
            # a stand-in curl: 403 for any URL containing $REFUSE, 200 for the rest
            curl.write_text('#!/bin/sh\nfor url; do :; done\n'
                            'if [ -n "$REFUSE" ] && case "$url" in *"$REFUSE"*) true;; *) false;; esac; '
                            'then printf 403; else printf 200; fi\n')
            curl.chmod(0o755)
            return subprocess.run(["bash", str(CI / "check-sources.sh")], capture_output=True, text=True,
                                  env={**os.environ, "PATH": f"{tmp}:{os.environ['PATH']}", "REFUSE": refuse})

    def test_all_reachable(self):
        result = self.run_check()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("files.kde.org", result.stdout)

    def test_refused_cache_fails_and_says_where(self):
        result = self.run_check("files.kde.org")
        self.assertEqual(result.returncode, 1)
        self.assertRegex(result.stdout, r"::error[^\n]*files\.kde\.org answers 403")

    def test_refused_mirror_fails(self):
        self.assertEqual(self.run_check("github.com/KDE/craft.git").returncode, 1)

    def test_invent_only_reported(self):
        # invent.kde.org is no longer used, only reported
        result = self.run_check("invent.kde.org")
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertRegex(result.stdout, r"info 403 https://invent\.kde\.org")


if __name__ == "__main__":
    unittest.main()
