# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The Homebrew cask (packaging/release/gen_cask.py and packaging/homebrew/)."""

import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "release"))

import gen_cask  # noqa: E402

SHA = "ab" * 32


def cask_for(version, sha=SHA) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        gen_cask.generate(version, sha, Path(tmp))
        assert (Path(tmp) / "README.md").is_file()
        return (Path(tmp) / "Casks" / "editsyn.rb").read_text()


def url_of(cask: str) -> str:
    version = re.search(r'^\s*version "([^"]+)"', cask, re.M).group(1)
    return re.search(r'^\s*url "([^"]+)"', cask, re.M).group(1).replace("#{version}", version)


class CaskTest(unittest.TestCase):
    def test_rp12_cask_installs_the_release(self):
        cask = cask_for("0.1.0")
        self.assertEqual(url_of(cask), "https://github.com/smitht06/red-kdenlive/releases/download/editsyn-v0.1.0/editsyn-0.1.0-macos-arm64.dmg")
        self.assertIn(f'sha256 "{SHA}"', cask)
        self.assertIn('cask "editsyn" do', cask)
        self.assertIn('app "EditSyn.app"', cask)
        self.assertIn("depends_on arch: :arm64", cask)
        self.assertIn("depends_on macos: :sonoma", cask)
        self.assertNotIn("__", cask)
        with self.assertRaises(ValueError):
            cask_for("0.1.0", "not-a-sha")

    def test_rp13_new_version_regenerates(self):
        old, new = cask_for("0.1.0"), cask_for("0.1.1")
        self.assertIn('version "0.1.1"', new)
        self.assertNotEqual(url_of(old), url_of(new))
        self.assertIn("editsyn-v0.1.1/editsyn-0.1.1-macos-arm64.dmg", url_of(new))

    def test_rp17_zap_spares_kdenlive(self):
        cask = cask_for("0.1.0")
        zap = cask[cask.index("\n  zap "):]  # the stanza, not the comment above it
        paths = re.findall(r'"([^"]+)"', zap)
        self.assertGreaterEqual(len(paths), 4)
        for path in paths:
            self.assertIn("io.github.smitht06.EditSyn", path)
            self.assertNotIn("kdenlive", path.lower())
        for place in ("Saved Application State", "Preferences", "Caches", "HTTPStorages"):
            self.assertTrue(any(place in p for p in paths), place)


if __name__ == "__main__":
    unittest.main()
