# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The licence files both packages ship (packaging/release/licences.py), from a temporary
Craft install database."""

import contextlib
import io
import json
import sqlite3
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "release"))

import licences  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]


class LicencesTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)
        self.craft = self.tmp / "craft"
        self.out = self.tmp / "out"
        self.rules = {
            "skip": {},
            "packages": {"libs/mlt": {"licences": ["LGPL-2.1-or-later"]}},
            "prefixes": {"kde/frameworks/": {"licences": ["MIT"]}},
        }
        self.installed = [("libs/mlt", "7.30.0"), ("kde/frameworks/tier1/kconfig", "6.21.0"), ("dev-utils/cmake", "4.1.0")]

    def run_main(self):
        db = self.craft / "etc" / "blueprints" / "install.db"
        db.parent.mkdir(parents=True, exist_ok=True)
        if db.exists():
            db.unlink()
        con = sqlite3.connect(db)
        con.execute(
            "CREATE TABLE packageList (packageId INTEGER PRIMARY KEY, prefix TEXT, packagePath TEXT,"
            " version TEXT, revision TEXT, cacheVersion TEXT)"
        )
        con.executemany(
            "INSERT INTO packageList (prefix, packagePath, version, revision, cacheVersion) VALUES (?, ?, ?, '', '26.12')",
            [(str(self.craft), path, version) for path, version in self.installed],
        )
        con.commit()
        con.close()
        bundled = self.tmp / "bundled.json"
        bundled.write_text(json.dumps(self.rules))
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            code = licences.main([str(self.craft), str(self.out)], bundled=bundled)
        return code, out.getvalue()

    def test_rp10_notices_list_bundled_packages(self):
        code, output = self.run_main()
        self.assertEqual(code, 0, output)
        notices = (self.out / "THIRD-PARTY-NOTICES.txt").read_text()
        self.assertRegex(notices, r"libs/mlt\s+7\.30\.0\s+LGPL-2\.1-or-later")
        self.assertRegex(notices, r"kde/frameworks/tier1/kconfig\s+6\.21\.0\s+MIT")
        self.assertNotIn("cmake", notices)
        for spdx in ("LGPL-2.1-or-later", "MIT"):
            self.assertEqual((self.out / f"{spdx}.txt").read_text(), (ROOT / "LICENSES" / f"{spdx}.txt").read_text())
        self.assertEqual((self.out / "EditSyn-COPYING.txt").read_text(), (ROOT / "COPYING").read_text())

    def test_rp10_unmapped_package_fails(self):
        self.installed.append(("libs/foo", "1.0"))
        code, output = self.run_main()
        self.assertEqual(code, 1)
        self.assertIn("libs/foo", output)

    def test_id_without_a_text_fails(self):
        self.rules["packages"]["libs/mlt"] = {"licences": ["LicenseRef-Nowhere"]}
        code, output = self.run_main()
        self.assertEqual(code, 1)
        self.assertIn("LicenseRef-Nowhere", output)

    def test_exact_path_then_longest_prefix(self):
        self.rules["prefixes"]["kde/"] = {"licences": ["BSD-3-Clause"]}
        self.rules["packages"]["kde/frameworks/tier1/kconfig"] = ["LGPL-2.1-or-later"]
        self.installed.append(("kde/frameworks/tier1/kcoreaddons", "6.21.0"))
        self.installed.append(("kde/plasma/breeze", "6.8.3"))
        code, output = self.run_main()
        self.assertEqual(code, 0, output)
        notices = (self.out / "THIRD-PARTY-NOTICES.txt").read_text()
        self.assertRegex(notices, r"kde/frameworks/tier1/kconfig\s+\S+\s+LGPL-2\.1-or-later\n")
        self.assertRegex(notices, r"kde/frameworks/tier1/kcoreaddons\s+\S+\s+MIT\n")
        self.assertRegex(notices, r"kde/plasma/breeze\s+\S+\s+BSD-3-Clause\n")

    def test_skip_list_and_tool_categories_are_left_out(self):
        self.rules["skip"] = {"libs/llvm": "not bundled"}
        self.installed += [("libs/llvm", "23"), ("craft/craft-core", "master"), ("virtual/base", "x"),
                           ("python-modules/meson", "1"), ("perl-modules/foo", "1"), ("core/cacert", "1")]
        code, output = self.run_main()
        self.assertEqual(code, 0, output)
        notices = (self.out / "THIRD-PARTY-NOTICES.txt").read_text()
        for left_out in ("llvm", "craft-core", "virtual/", "meson", "perl-modules", "cacert"):
            self.assertNotIn(left_out, notices)


class BundledJsonTest(unittest.TestCase):
    def test_every_licence_has_a_text_and_every_skip_a_reason(self):
        rules = json.loads((ROOT / "packaging" / "licenses" / "bundled.json").read_text())
        ids = set()
        for table in ("packages", "prefixes"):
            for name, rule in rules[table].items():
                found = licences.rule_ids(rule)
                self.assertTrue(found, name)
                ids.update(found)
        for spdx in sorted(ids):
            self.assertTrue(any((d / f"{spdx}.txt").is_file() for d in licences.TEXT_DIRS), spdx)
        for name, reason in rules["skip"].items():
            self.assertTrue(reason.strip(), name)

    def test_linux_build_packages_all_mapped(self):
        """Every package the Linux Craft root installed in CI (fixtures/linux-craft-packages.txt)
        has a licence, is skipped with a reason, or is a build tool: run 51406059884 stopped on
        nine Linux-only packages that bundled.json did not map."""
        rules = json.loads((ROOT / "packaging" / "licenses" / "bundled.json").read_text())
        fixture = Path(__file__).resolve().parent / "fixtures" / "linux-craft-packages.txt"
        packages = [(line, "") for line in fixture.read_text().splitlines() if line and not line.startswith("#")]
        self.assertGreater(len(packages), 250)
        with tempfile.TemporaryDirectory() as out:
            self.assertEqual(licences.write_licences(packages, rules, Path(out)), [])


if __name__ == "__main__":
    unittest.main()
