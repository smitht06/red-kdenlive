# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The structure of .github/workflows/release.yml. GitHub only runs the workflow once it is
on the default branch, so these tests are what checks it before its first run."""

import os
import re
import subprocess
import sys
import tempfile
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
    "actions/setup-python": "6d4fd22b20465ccc0f7354476588e8df7c9ca0e0",
}


UPDATE_WORKFLOW = ROOT / ".github" / "workflows" / "kdenlive-update.yml"

sys.path.insert(0, str(ROOT / "packaging" / "release"))
import kdenlive_updates  # noqa: E402


def load(path=WORKFLOW):
    workflow = yaml.safe_load(path.read_text())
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

    MAC_RUNS_ON = "${{ vars.MAC_RUNNER != '' && inputs.ref == '' && vars.MAC_RUNNER || 'macos-15' }}"

    @staticmethod
    def evaluate_mac_runs_on(expression: str, mac_runner: str, ref: str) -> str:
        """Evaluates the one expression shape the Mac jobs use, `a && b && c || d`, as GitHub
        does: && and || return an operand, and '' is falsy."""
        body = expression.removeprefix("${{").removesuffix("}}").strip()
        chain, fallback = body.split(" || ")
        values = {"vars.MAC_RUNNER": mac_runner, "inputs.ref": ref}

        def operand(text):
            text = text.strip()
            if " != " in text or " == " in text:
                op = " != " if " != " in text else " == "
                left, right = text.split(op)
                same = values[left.strip()] == right.strip().strip("'")
                return same if op == " == " else not same
            return values[text] if text in values else text.strip("'")

        value = None
        for part in chain.split(" && "):
            value = operand(part)
            if not value:
                break
        return value if value else operand(fallback)

    def test_mv_mac_runner_switch(self):
        """MV-1, MV-2, MV-3: MAC_RUNNER moves tag and manual Mac jobs to the VM label; a call
        from kdenlive-update (inputs.ref set, whatever the caller's event) keeps macos-15."""
        for job in ("mac", "smoke-mac"):
            self.assertEqual(self.jobs[job]["runs-on"], self.MAC_RUNS_ON, job)
        runs_on = self.jobs["mac"]["runs-on"]
        self.assertEqual(self.evaluate_mac_runs_on(runs_on, "", ""), "macos-15")
        self.assertEqual(self.evaluate_mac_runs_on(runs_on, "editsyn-tart", ""), "editsyn-tart")
        self.assertEqual(
            self.evaluate_mac_runs_on(runs_on, "editsyn-tart", "kdenlive-update/26.12"), "macos-15"
        )
        self.assertEqual(self.jobs["smoke-linux"]["runs-on"], "ubuntu-24.04")

    def test_mac_build_sets_up_python_for_craft(self):
        """Craft needs Python 3.11+; a VM runner's python3 may be Xcode's 3.9, so the Mac build
        installs its own before Craft runs, the same on GitHub's Macs and in the Tart VM."""
        steps = self.jobs["mac"]["steps"]
        setup = [i for i, s in enumerate(steps) if s.get("uses", "").startswith("actions/setup-python@")]
        self.assertEqual(len(setup), 1)
        self.assertEqual(str(steps[setup[0]]["with"]["python-version"]), "3.13")
        self.assertLess(setup[0], index_of(steps, "build-macos.sh"))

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
        self.assertEqual(linux["runs-on"], "ubuntu-24.04")
        self.assertEqual(mac["timeout-minutes"], 240)
        self.assertEqual(linux["timeout-minutes"], 240)
        # KDE's registry refuses GitHub's runners: the image is built from KDE's recipe, copied
        # into packaging/ci/alma9, before the Craft build runs in it.
        steps = linux["steps"]
        image = index_of(steps, "docker build -t editsyn-craft-alma9 packaging/ci/alma9")
        build = index_of(steps, "packaging/ci/build-linux.sh")
        self.assertLess(image, build)
        self.assertRegex(run_of(steps[build]), r"docker run [^\n]*\\\n(?:[^\n]*\\\n)*\s*editsyn-craft-alma9 \\")
        self.assertNotIn("invent-registry.kde.org", WORKFLOW.read_text())
        # KDE's servers refuse GitHub's runners: each build first checks what it downloads from.
        self.assertLess(index_of(steps, "packaging/ci/check-sources.sh"), image)
        mac_steps = mac["steps"]
        self.assertLess(index_of(mac_steps, "packaging/ci/check-sources.sh"), index_of(mac_steps, "packaging/ci/build-macos.sh"))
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
        # EditSyn alone first, so Ubuntu's Kdenlive (and the libraries it pulls in) can't hide a
        # library the Depends line misses; then Kdenlive, then EditSyn again on top of it (RP-7).
        alone = re.search(r"apt-get install -y[^\n]*\./dist/editsyn-[^\n]*\.deb", text)
        self.assertIsNotNone(alone)
        self.assertNotIn("kdenlive", alone.group(0))
        kdenlive = text.index("apt-get install -y --no-install-recommends kdenlive")
        again = text.index("apt-get install -y --reinstall ./dist/editsyn-")
        self.assertLess(alone.start(), text.index("ldd "))
        self.assertLess(text.index("ldd "), kdenlive)
        self.assertLess(text.index("smoke.py"), kdenlive)
        self.assertLess(kdenlive, again)
        self.assertLess(again, text.index("apt-get purge -y editsyn"))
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

    def test_rp8_ldd_check_runs(self):
        # Run the step itself, as GitHub runs a bash step (-e and pipefail), with a stand-in ldd
        # and a stand-in /opt/editsyn: a healthy bundle passes, a missing library fails. Like
        # the real ldd, the stand-in exits 1 on a file that is not an ELF object, such as an
        # executable script; run 51413462750 failed silently on one.
        steps = self.jobs["smoke-linux"]["steps"]
        script = run_of(steps[index_of(steps, "ldd ")])
        for missing, files in (("", ["lib/libeditsyn.so.1"]), ("libfoo.so.1", ["lib/libeditsyn.so.1"]),
                               ("", ["bin/editsyn-launcher"]), ("", ["lib/libeditsyn.so.1", "bin/editsyn-launcher"])):
            with self.subTest(missing=missing or "none", files=files), tempfile.TemporaryDirectory() as tmp:
                tmp = Path(tmp)
                for name in files:
                    path = tmp / "opt" / name
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_text("#!/bin/sh\n" if name.startswith("bin/") else "")
                    path.chmod(0o755 if name.startswith("bin/") else 0o644)
                (tmp / "bin").mkdir()
                ldd = tmp / "bin" / "ldd"
                ldd.write_text(
                    "#!/bin/sh\n"
                    "if [ \"$(head -c 2 \"$1\")\" = '#!' ]; then printf '\\tnot a dynamic executable\\n' >&2; exit 1; fi\n"
                    "printf '\\tlibc.so.6 => /lib/libc.so.6 (0x1)\\n'\n"
                    f"[ -z '{missing}' ] || printf '\\t{missing} => not found\\n'\n"
                )
                ldd.chmod(0o755)
                result = subprocess.run(
                    ["bash", "--noprofile", "--norc", "-eo", "pipefail", "-c",
                     script.replace("/opt/editsyn", str(tmp / "opt"))],
                    env={**os.environ, "PATH": f"{tmp / 'bin'}:{os.environ['PATH']}"},
                    capture_output=True, text=True)
                if missing:
                    self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                    self.assertIn(f"libeditsyn.so.1: \t{missing} => not found", result.stdout)
                    self.assertIn("::error", result.stdout)
                else:
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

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


class KdenliveUpdateWorkflowTest(unittest.TestCase):
    def setUp(self):
        self.workflow, self.on = load(UPDATE_WORKFLOW)
        self.jobs = self.workflow["jobs"]
        self.text = UPDATE_WORKFLOW.read_text()
        self.update = run_of(self.jobs["plan"]["steps"][index_of(self.jobs["plan"]["steps"], "kdenlive_updates.py merge")])

    def test_rp36_weekly_and_by_hand(self):
        self.assertEqual(self.on["schedule"], [{"cron": "0 6 * * 1"}])
        self.assertIn("workflow_dispatch", self.on)
        self.assertNotIn("push", self.on)
        self.assertEqual(self.workflow["permissions"],
                         {"contents": "write", "pull-requests": "write", "issues": "write", "statuses": "write"})

    def test_rp36_builds_the_update_branch(self):
        build = self.jobs["build"]
        self.assertEqual(build["uses"], "./.github/workflows/release.yml")
        self.assertEqual(build["with"]["ref"], "${{ matrix.branch }}")
        self.assertEqual(build["strategy"]["matrix"]["include"], "${{ fromJSON(needs.plan.outputs.builds) }}")
        self.assertIn("plan", build["needs"])
        self.assertNotIn("secrets", build)  # a call signs ad hoc and publishes nothing
        report = self.jobs["report"]
        self.assertEqual(" ".join(str(report["if"]).split()).split(" && ")[0], "always()")
        self.assertEqual(sorted(report["needs"]), ["build", "plan"])
        status = all_text(report)
        self.assertIn("statuses/$sha", status)
        self.assertIn("context=kdenlive-update/build", status)
        self.assertIn("needs.build.result", str(report))
        self.assertIn("target_url=", status)

    def test_rp37_one_pr_per_line(self):
        self.assertRegex(self.update, r'gh pr list --state open --head "\$branch" --base master')
        self.assertIn("gh pr edit", self.update)
        self.assertIn('gh pr create --base master --head "$branch"', self.update)
        self.assertIn("kdenlive_updates.py pr-body", self.update)
        pushes = re.findall(r"git push[^;\n]*", self.text)
        self.assertEqual(pushes, ['git push --force origin "HEAD:refs/heads/$branch"'])
        self.assertIn('case "$branch" in kdenlive-update/*)', self.update)

    def test_rp39_conflict_opens_issue(self):
        start = self.update.index('if [ "$status" = 2 ]')
        conflict = self.update[start:self.update.index("continue", start)]
        self.assertIn("git merge --abort", conflict)
        self.assertIn("kdenlive_updates.py issue-body", conflict)
        self.assertIn("gh issue create", conflict)
        self.assertIn("gh issue edit", conflict)
        self.assertIn('issue_title="Kdenlive $line update conflicts"', self.update)
        self.assertIn('gh issue create --title "$issue_title"', conflict)
        self.assertNotIn("gh pr", conflict)
        self.assertNotIn("git push", conflict)

    def test_rp40_plan_decides(self):
        plan = self.jobs["plan"]["steps"]
        self.assertLess(index_of(plan, "kdenlive_updates.py fetch"), index_of(plan, "kdenlive_updates.py plan --json"))
        self.assertIn("PLAN: ${{ steps.plan.outputs.plan }}", self.text)
        for line in ("line", "tag", "branch", "title"):
            self.assertIn(f'jq -r ".[$i].{line}"', self.update)
        self.assertNotIn("invent.kde.org", self.text)
        self.assertNotIn("KDE/kdenlive", self.text)
        self.assertNotRegex(self.text, r"git fetch[^\n]*master")

    def test_master_never_changed(self):
        for push in re.findall(r"git push[^\n]*", self.text):
            self.assertNotIn("master", push)
        self.assertNotIn("gh pr merge", self.text)
        self.assertNotIn("--auto", self.text)

    def test_rp37_hand_commits_left_alone(self):
        # A fix a developer pushed to an update branch is never force-pushed over.
        check = self.update.index('kdenlive_updates.py hand-commits "origin/$branch" --base origin/master')
        push = self.update.index('git push --force origin "HEAD:refs/heads/$branch"')
        self.assertLess(check, push)
        self.assertIn("continue", self.update[check:push])
        self.assertIn("::warning", self.update[check:push])
        self.assertIn(f'git config user.email "{kdenlive_updates.BOT_EMAIL}"', self.update)

    def test_gh_aims_at_this_repository(self):
        # in a fork gh may pick the parent repository: pull requests and issues stay here
        for job in ("plan", "report"):
            for step in self.jobs[job]["steps"]:
                if "gh " in step.get("run", ""):
                    self.assertEqual(step["env"]["GH_REPO"], "${{ github.repository }}", job)

    def test_refused_push_says_what_to_do(self):
        start = self.update.index('git push --force origin "HEAD:refs/heads/$branch"')
        refused = self.update[start:self.update.index("fi", start)]
        self.assertIn("::error", refused)
        self.assertIn("dev-docs/releasing.md", refused)
        self.assertIn("exit 1", refused)

    def test_release_call_publishes_nothing(self):
        workflow, on = load()
        ref = on["workflow_call"]["inputs"]["ref"]
        self.assertEqual((ref["type"], ref["required"]), ("string", True))
        for job in workflow["jobs"].values():
            for step in job["steps"]:
                if step.get("uses", "").startswith("actions/checkout@"):
                    self.assertEqual(step["with"]["ref"], "${{ inputs.ref || github.ref }}")
        for name in ("release", "apt-repo", "homebrew"):
            self.assertTrue(only_on_tag(workflow["jobs"][name]), name)
        # two update lines build at once: their calls must not cancel each other
        self.assertIn("inputs.ref", workflow["concurrency"]["group"])


if __name__ == "__main__":
    unittest.main()
