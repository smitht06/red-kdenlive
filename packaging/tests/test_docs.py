# SPDX-FileCopyrightText: 2026 EditSyn contributors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The install instructions and the release setup guide (RP-26, RP-27, RP-45)."""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
README = ROOT / "README.md"
GUIDE = ROOT / "dev-docs" / "releasing.md"
WORKFLOWS = ROOT / ".github" / "workflows"


class InstallDocsTest(unittest.TestCase):
    def test_rp26_install_instructions(self):
        readme = README.read_text()
        for line in (
            "brew install smitht06/editsyn/editsyn",
            "https://editsyn-apt.pages.dev/editsyn.gpg",
            "deb [signed-by=/usr/share/keyrings/editsyn.gpg] https://editsyn-apt.pages.dev stable main",
            "sudo apt install editsyn",
        ):
            self.assertIn(line, readme)

    def test_rp27_every_secret_documented(self):
        guide = GUIDE.read_text()
        secrets = set()
        for workflow in WORKFLOWS.glob("*.yml"):
            secrets |= set(re.findall(r"secrets\.([A-Z0-9_]+)", workflow.read_text()))
        self.assertTrue(secrets)
        for name in sorted(secrets):
            self.assertIn(name, guide)
        for words in ("Enable Actions", "homebrew-editsyn", "editsyn-apt", "EditSyn APT Repository"):
            self.assertIn(words, guide)

    def test_rp45_update_setup_steps(self):
        guide = GUIDE.read_text()
        for words in (
            "Allow GitHub Actions to create and approve pull requests",
            "Create a merge commit",
            "git push --force-with-lease origin master",
        ):
            self.assertIn(words, guide)


if __name__ == "__main__":
    unittest.main()
