# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""Release version and notes helpers (packaging/release/release_tools.py)."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "release"))

import release_tools  # noqa: E402

CMAKE = """cmake_minimum_required(VERSION 3.16)
set(KDENLIVE_VERSION "27.03.70")

# EditSyn's own version; packaging/release/release_tools.py set-version rewrites this line.
set(EDITSYN_VERSION "0.1.0")
project(Kdenlive VERSION ${KDENLIVE_VERSION})
"""

README = """# EditSyn

## Latest release

<!-- latest-release:start -->
No release yet.
<!-- latest-release:end -->

## Install
"""


class VersionTest(unittest.TestCase):
    def test_rp20_default_version(self):
        self.assertEqual(release_tools.next_version(["editsyn-v0.1.0"]), "editsyn-v0.1.1")
        self.assertEqual(release_tools.next_version(["editsyn-v0.1.0", "editsyn-v0.1.1rc1"]), "editsyn-v0.1.1")
        self.assertEqual(release_tools.next_version([]), "editsyn-v0.1.0")
        self.assertEqual(release_tools.next_version(["editsyn-v0.1.0"], "minor"), "editsyn-v0.2.0")
        self.assertEqual(release_tools.next_version(["editsyn-v0.1.0"], "major"), "editsyn-v1.0.0")
        # KDE's own tags live in the same repository (D20) and never count.
        self.assertEqual(release_tools.next_version(["v26.12.0", "v0.9.10", "editsyn-v0.1.0"]), "editsyn-v0.1.1")

    def test_rp24_rc_numbering(self):
        self.assertEqual(release_tools.next_prerelease(["editsyn-v0.1.0"]), "editsyn-v0.1.1rc1")
        self.assertEqual(
            release_tools.next_prerelease(["editsyn-v0.1.0", "editsyn-v0.1.1rc1"]), "editsyn-v0.1.1rc2"
        )
        self.assertEqual(release_tools.next_prerelease([]), "editsyn-v0.1.0rc1")
        self.assertEqual(release_tools.next_prerelease(["v26.12.0"]), "editsyn-v0.1.0rc1")

    def test_debian_version(self):
        self.assertEqual(release_tools.debian_version("0.1.1rc1"), "0.1.1~rc1")
        self.assertEqual(release_tools.debian_version("0.1.1"), "0.1.1")


class CMakeVersionTest(unittest.TestCase):
    def test_set_version(self):
        updated = release_tools.set_cmake_version(CMAKE, "0.1.1")
        self.assertEqual(updated, CMAKE.replace('set(EDITSYN_VERSION "0.1.0")', 'set(EDITSYN_VERSION "0.1.1")'))
        self.assertEqual(release_tools.cmake_version(updated), "0.1.1")
        self.assertEqual(release_tools.cmake_version(release_tools.set_cmake_version(CMAKE, "0.1.1rc2")), "0.1.1rc2")

    def test_set_version_needs_exactly_one_line(self):
        missing = CMAKE.replace('set(EDITSYN_VERSION "0.1.0")\n', "")
        with self.assertRaises(ValueError):
            release_tools.set_cmake_version(missing, "0.1.1")
        twice = CMAKE + 'set(EDITSYN_VERSION "0.1.0")\n'
        with self.assertRaises(ValueError):
            release_tools.set_cmake_version(twice, "0.1.1")
        with self.assertRaises(ValueError):
            release_tools.cmake_version(missing)

    def test_set_version_rejects_a_non_version(self):
        with self.assertRaises(ValueError):
            release_tools.set_cmake_version(CMAKE, "latest")


class ReadmeNotesTest(unittest.TestCase):
    def test_rp25_notes_in_readme(self):
        notes = "- Edit a whole sequence by its text\n- Remove silence"
        updated = release_tools.set_readme_notes(README, "0.1.1", notes)
        start = updated.index("<!-- latest-release:start -->") + len("<!-- latest-release:start -->")
        end = updated.index("<!-- latest-release:end -->")
        self.assertEqual(updated[start:end].strip("\n"), "### v0.1.1\n\n" + notes)
        self.assertTrue(updated.startswith("# EditSyn\n\n## Latest release\n\n<!-- latest-release:start -->"))
        self.assertTrue(updated.endswith("<!-- latest-release:end -->\n\n## Install\n"))

    def test_missing_markers(self):
        with self.assertRaises(ValueError):
            release_tools.set_readme_notes("# EditSyn\n", "0.1.1", "- notes")


if __name__ == "__main__":
    unittest.main()
