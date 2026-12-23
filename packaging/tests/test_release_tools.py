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


def _fake_ci(states, tag="editsyn-v0.1.1"):
    """fetch() that walks the tag's run through `states` (one per runs poll)."""
    calls = {"n": 0}

    def fetch(url):
        if "/jobs" in url:
            status, conclusion = states[min(calls["n"], len(states)) - 1]
            return {"jobs": [{"name": "mac", "status": status, "conclusion": conclusion}]}
        calls["n"] += 1
        status, conclusion = states[min(calls["n"], len(states)) - 1]
        return {"workflow_runs": [
            # A weekly Kdenlive update run and a run for another tag never count.
            {"id": 1, "head_branch": "master", "event": "schedule", "status": "in_progress", "conclusion": None},
            {"id": 2, "head_branch": "editsyn-v0.1.0", "event": "push", "status": "completed",
             "conclusion": "failure"},
            {"id": 7, "head_branch": tag, "event": "push", "status": status, "conclusion": conclusion,
             "html_url": "https://example.invalid/run/7"},
        ]}

    return fetch


def _assets(version, *suffixes):
    return [{"name": f"editsyn-{version}-{suffix}"} for suffix in suffixes or release_tools.EXPECTED_ASSETS]


def _published(release, apt, cask):
    def fetch_json(url):
        return release(url)

    def fetch_text(url):
        if url == release_tools.APT_PACKAGES:
            return f"Package: other\nVersion: 9\n\nPackage: editsyn\nVersion: {apt}\nArchitecture: amd64\n"
        if url == release_tools.CASK:
            return f'cask "editsyn" do\n  version "{cask}"\n  sha256 "x"\n'
        raise AssertionError(url)

    return {"fetch_json": fetch_json, "fetch_text": fetch_text}


class TrackingTest(unittest.TestCase):
    def test_rp23_verify_reports_each(self):
        def release(url):
            self.assertEqual(url, f"{release_tools.REPO_API}/releases/tags/editsyn-v0.1.1")
            return {"prerelease": False, "assets": _assets("0.1.1")}

        self.assertEqual(release_tools.verify("0.1.1", **_published(release, "0.1.1", "0.1.1")), [])
        self.assertEqual(
            release_tools.verify("0.1.1", **_published(release, "0.1.0", "0.1.1")),
            ["APT index is at 0.1.0, expected 0.1.1"],
        )
        no_deb = _published(lambda url: {"prerelease": False, "assets": _assets("0.1.1", "macos-arm64.dmg")},
                            "0.1.1", "0.1.1")
        problems = release_tools.verify("0.1.1", **no_deb)
        self.assertEqual(len(problems), 1)
        self.assertIn("editsyn-0.1.1-linux-x86_64.deb", problems[0])

    def test_rp24_rc_checks_only_the_prerelease(self):
        def release(prerelease):
            def fetch(url):
                self.assertEqual(url, f"{release_tools.REPO_API}/releases/tags/editsyn-v0.1.1rc1")
                return {"prerelease": prerelease, "assets": _assets("0.1.1rc1")}
            return fetch

        # Homebrew and apt stay on the last stable release: an rc never reaches them (D12).
        self.assertEqual(release_tools.verify("0.1.1rc1", **_published(release(True), "0.1.0", "0.1.0")), [])
        problems = release_tools.verify("0.1.1rc1", **_published(release(False), "0.1.0", "0.1.0"))
        self.assertEqual(problems, ["GitHub release editsyn-v0.1.1rc1 should be marked as a pre-release"])

    def test_watch_outcomes(self):
        out = []
        code = release_tools.watch("editsyn-v0.1.1", fetch=_fake_ci([("in_progress", None), ("completed", "success")]),
                                   sleep=lambda s: None, out=out.append)
        self.assertEqual(code, 0)
        self.assertIn("run 7 pending", out[0])
        self.assertIn("run 7 success", out[-1])
        self.assertIn("mac: success", out[-1])
        self.assertEqual(release_tools.watch("editsyn-v0.1.1", fetch=_fake_ci([("completed", "failure")]),
                                             sleep=lambda s: None, out=lambda s: None), 1)
        ticks = iter(range(0, 10_000, 100))
        self.assertEqual(release_tools.watch("editsyn-v0.1.1", fetch=_fake_ci([("in_progress", None)]), timeout=250,
                                             sleep=lambda s: None, clock=lambda: next(ticks), out=lambda s: None), 3)

    def test_watch_waits_for_the_run_to_appear(self):
        polls = {"n": 0}

        def fetch(url):
            if "/jobs" in url:
                return {"jobs": []}
            polls["n"] += 1
            runs = [] if polls["n"] < 3 else [{"id": 9, "head_branch": "editsyn-v0.1.1", "event": "push",
                                                "status": "completed", "conclusion": "success"}]
            return {"workflow_runs": runs}

        out = []
        self.assertEqual(release_tools.watch("editsyn-v0.1.1", fetch=fetch, sleep=lambda s: None, out=out.append), 0)
        self.assertIn("no CI run yet", out[0])  # printed once, not every poll
        self.assertEqual(polls["n"], 3)


if __name__ == "__main__":
    unittest.main()
