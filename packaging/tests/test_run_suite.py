# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The release test gate and its known-failure list (packaging/release/run_suite.py)."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "release"))

import run_suite  # noqa: E402

# Trimmed from `ctest --output-junit` on this build (keyframetest aborts, bundleidtest passes).
JUNIT = """<?xml version="1.0" encoding="UTF-8"?>
<testsuite name="(empty)"
	tests="3"
	failures="1"
	disabled="0"
	skipped="0"
	hostname=""
	time="1"
	timestamp="2026-12-23T09:14:42"
	>
	<testcase name="keyframetest" classname="keyframetest" time="1.08679" status="fail">
		<failure message="Subprocess aborted"/>
		<properties/>
		<system-out>keyframetest.cpp:74: FAILED</system-out>
	</testcase>
	<testcase name="bundleidtest" classname="bundleidtest" time="0.00500442" status="run">
		<properties/>
		<system-out>io.github.smitht06.EditSyn</system-out>
	</testcase>
	<testcase name="mixtest" classname="mixtest" time="0" status="notrun">
		<properties/>
		<system-out></system-out>
	</testcase>
</testsuite>
"""

KNOWN = """# Tests that already fail on the Mac; this list only shrinks.

keyframetest  # aborts in check_anim_identity
titlertest  # rendered title pixels differ
"""


class JudgeTest(unittest.TestCase):
    def test_rp19_unexpected_failure_stops(self):
        verdict = run_suite.judge({"movetest": False, "mixtest": True}, {})
        self.assertFalse(verdict.ok)
        self.assertEqual(verdict.failed, ["movetest"])

    def test_rp32_known_failure_goes_on(self):
        known = run_suite.read_known("keyframetest  # aborts in check_anim_identity\n")
        verdict = run_suite.judge({"keyframetest": False, "mixtest": True}, known)
        self.assertTrue(verdict.ok)
        self.assertEqual(verdict.known, ["keyframetest"])
        self.assertIn("keyframetest", run_suite.report(verdict))

    def test_rp33_listed_test_that_passes_stops(self):
        known = run_suite.read_known(KNOWN)
        verdict = run_suite.judge({"keyframetest": False, "titlertest": True}, known)
        self.assertFalse(verdict.ok)
        self.assertEqual(verdict.fixed, ["titlertest"])
        message = run_suite.report(verdict)
        self.assertIn("titlertest", message)
        self.assertIn("take it off", message)
        self.assertIn("known-failing-tests.txt", message)

    def test_a_listed_test_that_did_not_run_stops(self):
        verdict = run_suite.judge({"keyframetest": False}, run_suite.read_known(KNOWN))
        self.assertFalse(verdict.ok)
        self.assertEqual(verdict.missing, ["titlertest"])


class ParseTest(unittest.TestCase):
    def test_parse_junit(self):
        self.assertEqual(
            run_suite.parse_junit(JUNIT), {"keyframetest": False, "bundleidtest": True, "mixtest": False}
        )

    def test_read_known(self):
        self.assertEqual(
            run_suite.read_known(KNOWN),
            {"keyframetest": "aborts in check_anim_identity", "titlertest": "rendered title pixels differ"},
        )
        with self.assertRaises(ValueError):
            run_suite.read_known("keyframetest\n")
        with self.assertRaises(ValueError):
            run_suite.read_known("keyframetest  #   \n")

    def test_the_repository_list_names_a_reason_for_each(self):
        known = run_suite.read_known(run_suite.KNOWN_FILE.read_text(encoding="utf-8"))
        self.assertTrue(known)


if __name__ == "__main__":
    unittest.main()
