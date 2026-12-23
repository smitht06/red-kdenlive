# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""Kdenlive code that reads the application's version, now EditSyn's own (0.1.0).

MainWindow has no unit test harness, so this reads the source. It also catches a Kdenlive
update whose merge brings the upstream line back."""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MAINWINDOW = ROOT / "src" / "mainwindow.cpp"


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    end = re.compile(r"^}", re.M).search(source, start).end()
    return source[start:end]


class UpdateReminderTest(unittest.TestCase):
    def test_reminder_measures_kdenlive_not_editsyn(self):
        # Read as a Kdenlive YY.MM version, EditSyn's 0.1.0 is January 2000: every install would
        # be told it is more than a year old.
        body = function_body(MAINWINDOW.read_text(), "void MainWindow::checkMaxCacheSize()")
        self.assertIn("KDENLIVE_VERSION", body)
        self.assertNotIn("KAboutData::applicationData().version()", body)


if __name__ == "__main__":
    unittest.main()
