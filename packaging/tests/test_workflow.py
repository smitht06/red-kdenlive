# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The structure of .github/workflows/release.yml. GitHub only runs the workflow once it is
on the default branch, so these tests are what checks it before its first run."""

import re
import unittest
from pathlib import Path

try:
    import yaml
except ImportError:  # only this test needs PyYAML
    raise unittest.SkipTest("PyYAML is not installed")

ROOT = Path(__file__).resolve().parents[2]
WORKFLOW = ROOT / ".github" / "workflows" / "release.yml"
TAG = "github.event_name == 'push' && startsWith(github.ref, 'refs/tags/editsyn-v')"
PINNED = {
    "actions/checkout": "11d5960a326750d5838078e36cf38b85af677262",
    "actions/upload-artifact": "ea165f8d65b6e75b540449e92b4886f43607fa02",
    "actions/download-artifact": "d3f86a106a0bac45b974a628896c90dbdf5c8093",
    "softprops/action-gh-release": "3bb12739c298aeb8a4eeaf626c5b8d85266b0e65",
    "cloudflare/wrangler-action": "953926a2e2182532811c01a25e53647d93bf07c0",
    "webfactory/ssh-agent": "e83874834305fe9a4a2997156cb26c5de65a8555",
}


def load():
    workflow = yaml.safe_load(WORKFLOW.read_text())
    # PyYAML reads the bare key `on` as the boolean True
    triggers = workflow.get("on", workflow.get(True))
    return workflow, triggers


def run_of(step) -> str:
    return step.get("run", "") or ""


def only_on_tag(step) -> bool:
    condition = " ".join(str(step.get("if", "")).split())
    return TAG in condition and f"!({TAG})" not in condition


def index_of(steps, text) -> int:
    found = [i for i, step in enumerate(steps) if text in run_of(step)]
    if len(found) != 1:
        raise AssertionError(f"expected one step running {text!r}, found {len(found)}")
    return found[0]


def all_text(job) -> str:
    return "\n".join(run_of(s) for s in job["steps"])


class WorkflowTest(unittest.TestCase):
    def setUp(self):
        self.workflow, self.on = load()
        self.jobs = self.workflow["jobs"]

    def test_rp3_master_pushes_build_nothing(self):
        self.assertEqual(self.on["push"].get("tags"), ["editsyn-v*"])
        self.assertNotIn("branches", self.on["push"])
        for trigger in ("pull_request", "pull_request_target", "schedule"):
            self.assertNotIn(trigger, self.on)
        self.assertEqual(self.workflow["permissions"], {"contents": "read"})

    def test_rp2_manual_run_signs_ad_hoc(self):
        self.assertIn("workflow_dispatch", self.on)
        steps = self.jobs["mac"]["steps"]
        guarded = 0
        for step in steps:
            run = run_of(step)
            if (re.search(r"mac_package\.py (sign |notarize|sign-dmg|gatekeeper)", run)
                    or "create-keychain" in run or "secrets." in str(step.get("env", {}))):
                self.assertTrue(only_on_tag(step), step.get("name"))
                guarded += 1
        self.assertGreaterEqual(guarded, 6)
        adhoc = steps[index_of(steps, "mac_package.py adhoc")]
        self.assertEqual(" ".join(str(adhoc.get("if")).split()), f"!({TAG})")

    def test_rp5_secrets_checked_first(self):
        steps = self.jobs["mac"]["steps"]
        check = index_of(steps, "mac_package.py check-secrets")
        self.assertTrue(only_on_tag(steps[check]))
        self.assertLess(check, index_of(steps, "build-macos.sh"))

    def test_version_matches_tag_first(self):
        for job, build in (("mac", "build-macos.sh"), ("linux", "build-linux.sh")):
            steps = self.jobs[job]["steps"]
            version = index_of(steps, "release_tools.py current-version")
            run = run_of(steps[version])
            self.assertIn('"editsyn-v$V" != "$GITHUB_REF_NAME"', run, job)
            self.assertIn("exit 1", run, job)
            self.assertLess(version, index_of(steps, build), job)

    def test_build_jobs(self):
        mac, linux = self.jobs["mac"], self.jobs["linux"]
        self.assertEqual(mac["runs-on"], "macos-15")
        self.assertEqual(linux["runs-on"], "ubuntu-24.04")
        self.assertEqual(mac["timeout-minutes"], 240)
        self.assertEqual(linux["timeout-minutes"], 240)
        self.assertIn("invent-registry.kde.org/sysadmin/ci-images/craft-appimage-alma9", all_text(linux))
        self.assertIn("build_deb.py", all_text(linux))
        self.assertIn("--licences", all_text(linux))
        uploads = {job: [(s["with"]["name"], s.get("if")) for s in self.jobs[job]["steps"]
                         if s.get("uses", "").startswith("actions/upload-artifact@")] for job in ("mac", "linux")}
        # the package, and Craft's logs only when the job fails
        self.assertEqual(uploads, {"mac": [("mac-dmg", None), ("mac-craft-logs", "failure()")],
                                   "linux": [("linux-deb", None), ("linux-craft-logs", "failure()")]})
        self.assertIn("editsyn-$V-macos-arm64.dmg", all_text(mac))
        self.assertIn("kdenlive.entitlements", all_text(mac))

    def test_rp8_smoke_jobs(self):
        mac, linux = self.jobs["smoke-mac"], self.jobs["smoke-linux"]

        def downloads(job):
            return [s["with"]["name"] for s in job["steps"] if s.get("uses", "").startswith("actions/download-artifact@")]

        self.assertIn("mac", mac["needs"])
        self.assertEqual(downloads(mac), ["mac-dmg"])
        self.assertIn("smoke.py", all_text(mac))

        self.assertIn("linux", linux["needs"])
        container = linux["container"]
        self.assertEqual(container if isinstance(container, str) else container["image"], "ubuntu:22.04")
        self.assertEqual(downloads(linux), ["linux-deb"])
        text = all_text(linux)
        self.assertRegex(text, r"apt-get install -y[^\n]* kdenlive [^\n]*\./[^\n]*\.deb")
        self.assertIn("smoke.py", text)
        self.assertRegex(text, r"ldd[^\n]*")
        self.assertIn("not found", text)
        self.assertIn("/opt/editsyn", text)
        made = text.index("kdenliverc")
        purged = text.index("apt-get purge -y editsyn")
        self.assertLess(made, purged)
        self.assertGreater(text.rindex("kdenliverc"), purged)

        for job in (mac, linux):
            self.assertIn("THIRD-PARTY-NOTICES.txt", all_text(job))
            self.assertIn("tests/dataset/test-mix.kdenlive", all_text(job))
            self.assertIn("-name ffprobe -type f", all_text(job))

    def test_rp1_rp11_release_job(self):
        release = self.jobs["release"]
        self.assertEqual(sorted(release["needs"]), ["linux", "mac", "smoke-linux", "smoke-mac"])
        self.assertTrue(only_on_tag(release))
        self.assertEqual(release["permissions"], {"contents": "write"})
        downloads = [s["with"]["name"] for s in release["steps"] if s.get("uses", "").startswith("actions/download-artifact@")]
        self.assertEqual(sorted(downloads), ["linux-deb", "mac-dmg"])
        publish = [s for s in release["steps"] if s.get("uses", "").startswith("softprops/action-gh-release@")]
        self.assertEqual(len(publish), 1)
        options = publish[0]["with"]
        self.assertEqual(options["files"].split(), ["artifacts/editsyn-*"])
        self.assertEqual(options["prerelease"], "${{ contains(github.ref_name, 'rc') }}")
        self.assertIn("https://github.com/smitht06/red-kdenlive/tree/${{ github.ref_name }}", options["body"])

    def test_rp16_rc_leaves_homebrew_and_apt(self):
        for name in ("apt-repo", "homebrew"):
            job = self.jobs[name]
            condition = " ".join(str(job["if"]).split())
            self.assertIn(TAG, condition, name)
            self.assertIn("!contains(github.ref_name, 'rc')", condition, name)
            self.assertNotIn("workflow_dispatch", condition, name)
            self.assertIn("release", job["needs"], name)

    def test_rp15_remote_asset_hashed(self):
        for name, hashing in (("apt-repo", "gen_apt_index.py"), ("homebrew", "sha256sum")):
            steps = self.jobs[name]["steps"]
            download = [i for i, s in enumerate(steps)
                        if "curl -fL" in run_of(s) and "releases/download/editsyn-v" in run_of(s)]
            self.assertEqual(len(download), 1, name)
            self.assertLess(download[0], index_of(steps, hashing), name)
            for step in steps:  # the build artifact is never what gets hashed
                self.assertFalse(step.get("uses", "").startswith("actions/download-artifact@"), name)

    def test_publishing_targets(self):
        apt, brew = all_text(self.jobs["apt-repo"]), all_text(self.jobs["homebrew"])
        self.assertIn('--export "EditSyn APT Repository"', apt)
        self.assertIn("editsyn.gpg", apt)
        self.assertIn("packaging/apt/_redirects", apt)
        deploy = [s for s in self.jobs["apt-repo"]["steps"] if s.get("uses", "").startswith("cloudflare/wrangler-action@")]
        self.assertIn("--project-name=editsyn-apt --branch=main", deploy[0]["with"]["command"])
        self.assertIn("git@github.com:smitht06/homebrew-editsyn.git", brew)
        keys = [s for s in self.jobs["homebrew"]["steps"] if s.get("uses", "").startswith("webfactory/ssh-agent@")]
        self.assertEqual(keys[0]["with"]["ssh-private-key"], "${{ secrets.TAP_DEPLOY_KEY }}")
        self.assertIn("gen_cask.py", brew)

    def test_actions_pinned_to_full_commits(self):
        for job in self.jobs.values():
            for step in job.get("steps", []):
                if "uses" in step:
                    action, _, ref = step["uses"].partition("@")
                    self.assertEqual(ref.split()[0], PINNED[action], step["uses"])


if __name__ == "__main__":
    unittest.main()
