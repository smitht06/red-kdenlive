# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The apt repository index (packaging/release/gen_apt_index.py) and the Pages redirect
that serves the .deb from the GitHub release."""

import contextlib
import gzip
import hashlib
import io
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "release"))

import gen_apt_index  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
FILENAME = "pool/main/e/editsyn/editsyn-0.1.0-linux-x86_64.deb"


class AptIndexTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)
        self.deb = self.tmp / "editsyn.deb"
        self.deb.write_bytes(b"!<arch>\n" + b"x" * 1000)
        self.control = self.tmp / "control"
        self.control.write_text("Package: editsyn\nVersion: 0.1.0\nArchitecture: amd64\n")
        self.out = self.tmp / "repo"
        with contextlib.redirect_stdout(io.StringIO()):
            code = gen_apt_index.main([str(self.deb), FILENAME, str(self.out), str(self.control)])
        self.assertEqual(code, 0)
        self.dists = self.out / "dists" / "stable"

    def test_rp14_index_lists_the_deb(self):
        packages = (self.dists / "main" / "binary-amd64" / "Packages").read_text()
        self.assertIn("Package: editsyn\n", packages)
        self.assertIn(f"Filename: {FILENAME}\n", packages)
        self.assertIn(f"Size: {self.deb.stat().st_size}\n", packages)
        self.assertIn(f"SHA256: {hashlib.sha256(self.deb.read_bytes()).hexdigest()}\n", packages)
        gz = (self.dists / "main" / "binary-amd64" / "Packages.gz").read_bytes()
        self.assertEqual(gzip.decompress(gz).decode(), packages)

        release = (self.dists / "Release").read_text()
        self.assertIn("Origin: EditSyn\n", release)
        self.assertIn("Label: EditSyn\n", release)
        self.assertIn("Suite: stable\n", release)
        sha256 = release[release.index("SHA256:"):]
        for name in ("Packages", "Packages.gz"):
            data = (self.dists / "main" / "binary-amd64" / name).read_bytes()
            self.assertRegex(sha256, rf"\n {hashlib.sha256(data).hexdigest()} +{len(data)} main/binary-amd64/{name}\n")

    def test_rp15_redirect_serves_the_release_asset(self):
        rules = [line.split() for line in (ROOT / "packaging" / "apt" / "_redirects").read_text().splitlines()
                 if line.strip() and not line.startswith("#")]
        self.assertEqual(rules, [[
            "/pool/main/e/editsyn/editsyn-:ver-linux-x86_64.deb",
            "https://github.com/smitht06/red-kdenlive/releases/download/editsyn-v:ver/editsyn-:ver-linux-x86_64.deb",
            "302",
        ]])
        self.assertTrue(FILENAME.startswith("pool/main/e/editsyn/editsyn-"))

    def test_readme_installs_with_the_signed_source(self):
        readme = (ROOT / "packaging" / "apt" / "README.md").read_text()
        self.assertIn("https://editsyn-apt.pages.dev/editsyn.gpg", readme)
        self.assertIn("signed-by=/usr/share/keyrings/editsyn.gpg] https://editsyn-apt.pages.dev stable main", readme)
        self.assertIn("sudo apt install editsyn", readme)


if __name__ == "__main__":
    unittest.main()
