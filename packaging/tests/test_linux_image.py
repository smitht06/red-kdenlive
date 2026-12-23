# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The Linux build image (packaging/ci/alma9): KDE's craft-appimage-alma9 recipe, built by
the linux job itself because KDE's registry refuses GitHub's runners."""

import re
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
IMAGE = ROOT / "packaging" / "ci" / "alma9"


class LinuxImageTest(unittest.TestCase):
    def test_kdes_base_and_recipe(self):
        dockerfile = (IMAGE / "Dockerfile").read_text()
        self.assertEqual(re.findall(r"^FROM (\S+)", dockerfile, re.M), ["almalinux:9.8"])  # glibc 2.34
        self.assertIn("COPY build.sh", dockerfile)
        recipe = (IMAGE / "build.sh").read_text()
        self.assertIn("SPDX-License-Identifier: GPL-2.0-or-later", recipe)
        self.assertIn("craft-appimage-alma9", recipe)  # where it was copied from
        self.assertIn("set -e", recipe)

    def test_what_build_linux_sh_needs(self):
        recipe = (IMAGE / "build.sh").read_text()
        for package in ("git-core", "cmake", "gcc-toolset-14", "python3.11-devel", "python3.11-pip", "fuse"):
            self.assertRegex(recipe, re.compile(rf"^\s+{re.escape(package)}\b", re.M), package)
        script = (ROOT / "packaging" / "ci" / "build-linux.sh").read_text()
        self.assertIn("python3.11", script)
        self.assertIn("/opt/rh/gcc-toolset-14/enable", script)

    def test_no_gitlab_runner(self):
        # KDE's image installs GitLab's runner for its own CI; a GitHub build has no use for it.
        self.assertNotIn("gitlab-runner", (IMAGE / "build.sh").read_text())

    def test_recipe_is_valid_bash(self):
        result = subprocess.run(["bash", "-n", str(IMAGE / "build.sh")], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
