# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""packaging/ci/mac_vm_runner.py against stand-in tart, gh, sudo and softnet programs.

The stand-ins share one JSON state file (queued jobs, VMs, images) and log every call with
its argv and stdin, so the tests check what the script really asks the tools to do."""

import contextlib
import io
import json
import os
import signal
import subprocess
import sys
import tempfile
import textwrap
import time
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "packaging" / "ci"))
import mac_vm_runner  # noqa: E402

REPO = "smitht06/red-kdenlive"
LABEL = "editsyn-tart"
JIT = "SECRET-JIT"

# Shared by every stand-in: a locked read-modify-write of the state file and a call log.
COMMON = r'''
import fcntl, json, os, sys, time
STATE = os.environ["FAKE_STATE"]
LOG = os.environ["FAKE_LOG"]

def update(fn=None):
    with open(STATE + ".lock", "w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        with open(STATE) as f:
            state = json.load(f)
        result = fn(state) if fn else None
        if fn:
            tmp = STATE + ".tmp"
            with open(tmp, "w") as f:
                json.dump(state, f)
            os.replace(tmp, STATE)
        return state, result

def log(tool, argv, stdin=None):
    with open(LOG, "a") as f:
        f.write(json.dumps({"tool": tool, "argv": argv, "stdin": stdin}) + "\n")

def out(value):
    sys.stdout.write(json.dumps(value) if not isinstance(value, str) else value)
    sys.stdout.write("\n")
'''

FAKE_TART = COMMON + r'''
argv = sys.argv[1:]
cmd = argv[0]
if cmd == "exec" and "-i" in argv:
    data = sys.stdin.read()
    log("tart", argv, data)
else:
    log("tart", argv)

if cmd == "list":
    state, _ = update()
    out([{"Name": n, "Source": "OCI"} for n in state["images"]] +
        [{"Name": n, "Source": "local"} for n in state["vms"]])
elif cmd == "clone":
    update(lambda s: s["vms"].update({argv[2]: "stopped"}))
elif cmd == "set":
    pass
elif cmd == "run":
    name = argv[1]
    update(lambda s: s["vms"].update({name: "running"}))
    while True:
        state, _ = update()
        if state["vms"].get(name) != "running":
            break
        time.sleep(0.05)
elif cmd == "exec" and "-i" not in argv:
    state, _ = update()
    sys.exit(0 if state.get("agent_ready", True) and state["vms"].get(argv[1]) == "running" else 1)
elif cmd == "exec":
    vm = argv[2]
    if update()[0].get("runner_offline"):
        while True:
            time.sleep(0.05)
    def take(s):
        for job in s["jobs"]:
            if job["status"] == "queued":
                if s.get("taken_elsewhere"):
                    job["status"] = "completed"
                    return None
                job["status"] = "in_progress"
                job["runner_name"] = vm
                s["busy"] = True
                return job["name"]
        return None
    _, taken = update(take)
    if taken is None:
        while True:
            time.sleep(0.05)
    def taken_job(s):
        return next(j for j in s["jobs"] if j["name"] == taken)
    time.sleep(update()[0].get("job_seconds", 0.2))
    if update(lambda s: taken_job(s).get("hold"))[1]:
        while True:
            time.sleep(0.05)
    def finish(s):
        taken_job(s)["status"] = "completed"
        s["jobs"].extend(s.get("then", {}).pop(taken, []))
        s["busy"] = False
        s["runner_gone"] = True
    update(finish)
    if update()[0].get("runner_hangs"):
        while True:
            time.sleep(0.05)
elif cmd == "stop":
    update(lambda s: s["vms"].update({argv[1]: "stopped"}) if argv[1] in s["vms"] else None)
elif cmd == "delete":
    update(lambda s: s["vms"].pop(argv[1], None))
elif cmd == "pull":
    update(lambda s: s["images"].append(argv[1]))
'''

FAKE_GH = COMMON + r'''
argv = sys.argv[1:]
log("gh", argv)
state, _ = update()
repo = "repos/''' + REPO + r'''/actions"

if argv[:2] == ["auth", "status"]:
    sys.exit(0 if state.get("gh_auth", True) else 1)
if argv[:2] == ["auth", "token"]:
    out("TOKEN-MUST-NOT-BE-READ")
    sys.exit(0)
if argv[0] != "api":
    sys.exit(2)
method = argv[argv.index("-X") + 1] if "-X" in argv else "GET"
path = next(a for a in argv[1:] if a.startswith("repos/"))
if path.startswith(repo + "/runners/generate-jitconfig") and method == "POST":
    out({"runner": {"id": 7, "name": "x"}, "encoded_jit_config": "''' + JIT + r'''"})
elif path.startswith(repo + "/runners/") and method == "DELETE":
    rid = int(path.rsplit("/", 1)[1])
    update(lambda s: s.__setitem__("runners", [r for r in s.get("runners", []) if r["id"] != rid]))
    sys.exit(0)
elif path == repo + "/runners/7":
    if state.get("runner_gone"):
        sys.stderr.write("HTTP 404\n"); sys.exit(1)
    out({"id": 7, "busy": state.get("busy", False)})
elif path.startswith(repo + "/runners"):
    if not state.get("runner_admin", True):
        sys.stderr.write("HTTP 403\n"); sys.exit(1)
    listed = state.get("runners", [])
    out({"total_count": len(listed), "runners": listed})
elif path.startswith(repo + "/runs?"):
    def fail(s):
        if s.get("fail_runs", 0) > 0:
            s["fail_runs"] -= 1
            return True
        return False
    if update(fail)[1]:
        sys.stderr.write("HTTP 502\n"); sys.exit(1)
    status = path.split("status=")[1].split("&")[0]
    listed = []
    for run_id, meta in state.get("runs", {"1": {}}).items():
        open_jobs = [j for j in state["jobs"] if str(j.get("run", 1)) == run_id and j["status"] != "completed"]
        if ("in_progress" if open_jobs else "completed") == status:
            listed.append({"id": int(run_id), "status": status,
                           "path": meta.get("path", ".github/workflows/release.yml"),
                           "event": meta.get("event", "push"),
                           "head_repository": {"full_name": meta.get("head", "''' + REPO + r'''")}})
    out({"workflow_runs": listed})
elif "/runs/" in path and "/jobs" in path:
    run_id = path.split("/runs/")[1].split("/")[0]
    out({"jobs": [{"name": j["name"], "status": j["status"], "runner_name": j.get("runner_name"),
                   "labels": j.get("labels", ["''' + LABEL + r'''"])}
                  for j in state["jobs"] if str(j.get("run", 1)) == run_id]})
else:
    sys.stderr.write("unexpected " + path + "\n"); sys.exit(3)
'''

FAKE_SUDO = COMMON + r'''
log("sudo", sys.argv[1:])
state, _ = update()
sys.exit(0 if state.get("sudo_ok", True) else 1)
'''

FAKE_SOFTNET = "import sys\nsys.exit(0)\n"


class Harness:
    def __init__(self, tmp: Path, **state):
        self.tmp = tmp
        self.bin = tmp / "bin"
        self.bin.mkdir()
        self.state_path = tmp / "state.json"
        self.log_path = tmp / "calls.log"
        self.log_path.write_text("")
        base = {"images": [mac_vm_runner.IMAGE], "vms": {}, "jobs": []}
        base.update(state)
        self.state_path.write_text(json.dumps(base))
        tools = {"tart": FAKE_TART, "gh": FAKE_GH, "sudo": FAKE_SUDO, "softnet": FAKE_SOFTNET}
        for name, body in tools.items():
            if name == "tart" and state.get("no_tart"):
                continue
            path = self.bin / name
            path.write_text(f"#!{sys.executable}\n" + body)
            path.chmod(0o755)
        self.env = {
            "PATH": f"{self.bin}:/usr/bin:/bin",
            "FAKE_STATE": str(self.state_path),
            "FAKE_LOG": str(self.log_path),
            "TART_HOME": str(tmp / "tart-home"),
        }

    def state(self):
        return json.loads(self.state_path.read_text())

    def calls(self, tool=None):
        rows = [json.loads(line) for line in self.log_path.read_text().splitlines() if line]
        return [r for r in rows if tool is None or r["tool"] == tool]

    def tart(self, cmd):
        return [c["argv"] for c in self.calls("tart") if c["argv"][0] == cmd]

    def main(self, *args, free_gib=500):
        argv = ["--repo", REPO, "--label", LABEL, "--poll", "0.05", "--idle-exit", "0.3", *args]
        buf = io.StringIO()
        usage = mock.Mock(return_value=mock.Mock(free=free_gib * 2**30))
        with mock.patch.dict(os.environ, self.env, clear=False), \
                mock.patch.object(mac_vm_runner.shutil, "disk_usage", usage), \
                contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
            code = mac_vm_runner.main(argv)
        self.output = buf.getvalue()
        self.disk_usage = usage
        return code


def job(name, status="queued"):
    return {"name": name, "status": status}


class MacVmRunnerTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)

    def tearDown(self):
        self._tmp.cleanup()

    def harness(self, **state):
        return Harness(self.tmp, **state)

    def test_mv4_one_job_one_vm(self):
        """MV-4: a queued Mac job gets a fresh clone of the pinned image, sized 8 CPUs / 16 GB,
        whose single-use runner takes it; afterwards the VM is gone."""
        h = self.harness(jobs=[job("mac")])
        self.assertEqual(h.main(), 0)
        clone = h.tart("clone")
        self.assertEqual(len(clone), 1)
        self.assertEqual(clone[0][1], mac_vm_runner.IMAGE)
        vm = clone[0][2]
        self.assertRegex(vm, r"^editsyn-runner-[0-9a-f]{8}$")
        self.assertIn(["set", vm, "--cpu", "8", "--memory", "16384"], h.tart("set"))
        order = [c["argv"][0] for c in h.calls("tart") if c["argv"][0] in ("clone", "set", "run", "stop", "delete")]
        self.assertEqual(order, ["clone", "set", "run", "stop", "delete"])
        runner = [a for a in h.tart("exec") if "-i" in a]
        self.assertEqual(len(runner), 1)
        self.assertIn(mac_vm_runner.RUNNER, " ".join(runner[0]))
        self.assertEqual(h.state()["vms"], {})
        self.assertEqual(h.state()["jobs"][0]["status"], "completed")

    def test_mv5_smoke_test_gets_a_new_vm(self):
        """MV-5: the smoke test queued after the build runs in a second, new VM."""
        h = self.harness(jobs=[job("mac")], then={"mac": [job("smoke-mac")]})
        self.assertEqual(h.main(), 0)
        vms = [a[2] for a in h.tart("clone")]
        self.assertEqual(len(vms), 2)
        self.assertNotEqual(vms[0], vms[1])
        self.assertEqual(sorted(a[1] for a in h.tart("delete")), sorted(vms))
        self.assertEqual(h.state()["vms"], {})

    def test_mv6_interrupt_cleans_up(self):
        """MV-6: Ctrl-C while a job runs stops and deletes the VM and removes the runner."""
        h = self.harness(jobs=[job("mac")], job_seconds=30)
        env = dict(os.environ, **h.env)
        proc = subprocess.Popen(
            [sys.executable, str(ROOT / "packaging/ci/mac_vm_runner.py"), "--repo", REPO,
             "--label", LABEL, "--poll", "0.05"],
            env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        deadline = time.time() + 20
        while time.time() < deadline and not h.state().get("busy"):
            time.sleep(0.05)
        self.assertTrue(h.state().get("busy"), "the fake runner never took the job")
        proc.send_signal(signal.SIGINT)
        out, _ = proc.communicate(timeout=30)
        self.assertEqual(proc.returncode, 130, out)
        self.assertEqual(h.state()["vms"], {}, out)
        deletes = [c["argv"] for c in h.calls("gh") if "DELETE" in c["argv"]]
        self.assertTrue(any(f"repos/{REPO}/actions/runners/7" in a for a in deletes), deletes)
        self.assertNotIn(JIT, out)

    def test_mv7_exits_when_nothing_waits(self):
        """MV-7: no queued or running Mac job for the label: exit 0, saying so, no VM."""
        h = self.harness(jobs=[])
        self.assertEqual(h.main(), 0)
        self.assertIn(f"no Mac job waiting for {LABEL}", h.output)
        self.assertEqual(h.tart("clone"), [])

    def test_mv7_other_labels_are_not_served(self):
        """MV-7: jobs waiting for other labels (GitHub's macos-15) are not ours."""
        h = self.harness(jobs=[{"name": "mac", "status": "queued", "labels": ["macos-15"]}])
        self.assertEqual(h.main(), 0)
        self.assertEqual(h.tart("clone"), [])

    def test_mv8_jit_config_only_on_stdin(self):
        """MV-8: the single-use config reaches the VM only on the runner's stdin: never in an
        argv, never in the output; the developer's token is never read."""
        h = self.harness(jobs=[job("mac")])
        self.assertEqual(h.main(), 0)
        for call in h.calls():
            self.assertNotIn(JIT, " ".join(call["argv"]), call)
        stdins = [c["stdin"] for c in h.calls("tart") if c["stdin"]]
        self.assertEqual([s.strip() for s in stdins], [JIT])
        self.assertNotIn(JIT, h.output)
        self.assertFalse([c for c in h.calls("gh") if c["argv"][:2] == ["auth", "token"]])
        jit = [c["argv"] for c in h.calls("gh") if any("generate-jitconfig" in a for a in c["argv"])]
        self.assertEqual(len(jit), 1)
        self.assertIn(f"labels[]={LABEL}", jit[0])

    def test_mv9_softnet_and_no_shared_folder(self):
        """MV-9: every VM starts with softnet isolation, headless, and without --dir."""
        h = self.harness(jobs=[job("mac")], then={"mac": [job("smoke-mac")]})
        self.assertEqual(h.main(), 0)
        runs = h.tart("run")
        self.assertEqual(len(runs), 2)
        for argv in runs:
            self.assertIn("--net-softnet", argv)
            self.assertIn("--no-graphics", argv)
            self.assertFalse([a for a in argv if a.startswith("--dir")], argv)
            self.assertFalse([a for a in argv if a.startswith("--net-softnet-allow")], argv)

    def test_mv9_public_dns_before_the_runner(self):
        """MV-9: softnet blocks the host, which is also the VM's DHCP DNS server, so public DNS
        servers are set in the VM before its runner starts."""
        h = self.harness(jobs=[job("mac")])
        self.assertEqual(h.main(), 0)
        execs = h.tart("exec")
        dns = [i for i, a in enumerate(execs) if "networksetup -setdnsservers" in " ".join(a)]
        runner = [i for i, a in enumerate(execs) if "-i" in a]
        self.assertEqual(len(dns), 1)
        self.assertIn("1.1.1.1 8.8.8.8", " ".join(execs[dns[0]]))
        self.assertLess(dns[0], runner[0])

    def assert_refused(self, h, *fragments):
        self.assertEqual(h.main(), 1)
        for fragment in fragments:
            self.assertIn(fragment, h.output)
        self.assertEqual(h.tart("clone"), [])
        self.assertEqual(h.tart("pull"), [])

    def test_mv10_no_tart(self):
        """MV-10: without Tart nothing starts, and the install command is named."""
        self.assert_refused(self.harness(no_tart=True, jobs=[job("mac")]),
                            "brew install openai/tools/tart")

    def test_mv10_no_gh_login(self):
        """MV-10: without a gh login nothing starts."""
        self.assert_refused(self.harness(gh_auth=False, jobs=[job("mac")]), "gh auth login")

    def test_mv10_no_runner_access(self):
        """MV-10: a gh login that can't manage the repository's runners is refused too."""
        self.assert_refused(self.harness(runner_admin=False, jobs=[job("mac")]),
                            "can't manage the runners")

    def test_mv10_softnet_not_set_up(self):
        """MV-10: softnet without the setuid bit and without passwordless sudo is refused, and
        the two setup commands are named."""
        self.assert_refused(self.harness(sudo_ok=False, jobs=[job("mac")]),
                            "sudo chown root:wheel", "sudo chmod u+s")

    def test_mv11_low_disk(self):
        """MV-11: the image must be pulled and the Tart volume has 50 GiB free: no download."""
        h = self.harness(images=[], jobs=[job("mac")])
        self.assertEqual(h.main(free_gib=50), 1)
        self.assertIn("needs 100 GiB free", h.output)
        self.assertEqual(h.tart("pull"), [])
        checked = Path(h.disk_usage.call_args[0][0])
        self.assertTrue(str(checked).startswith(str(self.tmp)), checked)

    def test_mv11_pulls_with_room(self):
        """MV-11: with room, the missing image is pulled once before the first VM."""
        h = self.harness(images=[], jobs=[job("mac")])
        self.assertEqual(h.main(free_gib=200), 0)
        self.assertEqual(h.tart("pull"), [["pull", mac_vm_runner.IMAGE]])

    def test_job_taken_elsewhere_does_not_strand_a_vm(self):
        """Review focus: the job is taken by another runner while the VM boots; the idle
        runner is given up after --runner-wait, its VM deleted and the runner removed."""
        h = self.harness(jobs=[job("mac")], taken_elsewhere=True)
        self.assertEqual(h.main("--runner-wait", "0.5"), 0)
        self.assertEqual(len(h.tart("clone")), 1)
        self.assertEqual(h.state()["vms"], {})
        deletes = [c["argv"] for c in h.calls("gh") if "DELETE" in c["argv"]]
        self.assertTrue(deletes)

    def no_vm_left(self, h):
        self.assertEqual(h.state()["vms"], {}, h.output if hasattr(h, "output") else "")

    def test_review1_runner_that_never_connects_is_given_up(self):
        """Review 1: a runner that never takes a job (offline in the VM) doesn't keep its VM:
        after --runner-wait the VM is deleted and a fresh one tried, at most 3 times, then the
        script exits 1."""
        h = self.harness(jobs=[job("mac")], runner_offline=True)
        self.assertEqual(h.main("--runner-wait", "0.3"), 1)
        self.assertEqual(len(h.tart("clone")), 3)
        self.assertIn("no runner took a job in 3 VMs", h.output)
        self.no_vm_left(h)

    def test_review2_runner_hung_after_its_job(self):
        """Review 2: the job finished and GitHub removed the runner, but tart exec never
        returns: the VM is given up after --done-grace and the next job still gets served."""
        h = self.harness(jobs=[job("mac")], then={"mac": [job("smoke-mac")]}, runner_hangs=True)
        self.assertEqual(h.main("--done-grace", "0.3"), 0)
        self.assertEqual(len(h.tart("clone")), 2)
        self.assertTrue(all(j["status"] == "completed" for j in h.state()["jobs"]))
        self.no_vm_left(h)

    def run_script(self, h, *args):
        env = dict(os.environ, **h.env)
        return subprocess.Popen(
            [sys.executable, str(ROOT / "packaging/ci/mac_vm_runner.py"), "--repo", REPO,
             "--label", LABEL, "--poll", "0.05", *args],
            env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)

    def wait_busy(self, h):
        deadline = time.time() + 20
        while time.time() < deadline and not h.state().get("busy"):
            time.sleep(0.05)
        self.assertTrue(h.state().get("busy"), "the fake runner never took the job")

    def test_review3_sigterm_and_sighup_clean_up(self):
        """Review 3: SIGTERM and SIGHUP (terminal closed) clean up like Ctrl-C."""
        for sig in (signal.SIGTERM, signal.SIGHUP):
            with self.subTest(sig=sig):
                tmp = Path(tempfile.mkdtemp(dir=self.tmp))
                h = Harness(tmp, jobs=[job("mac")], job_seconds=30)
                proc = self.run_script(h)
                self.wait_busy(h)
                proc.send_signal(sig)
                out, _ = proc.communicate(timeout=30)
                self.assertEqual(proc.returncode, 130, out)
                self.no_vm_left(h)

    def test_review3_second_ctrl_c_during_cleanup(self):
        """Review 3: a second Ctrl-C while cleaning up doesn't cut the cleanup short."""
        h = self.harness(jobs=[job("mac")], job_seconds=30)
        proc = self.run_script(h)
        self.wait_busy(h)
        proc.send_signal(signal.SIGINT)
        time.sleep(0.02)
        proc.send_signal(signal.SIGINT)
        out, _ = proc.communicate(timeout=30)
        self.assertEqual(proc.returncode, 130, out)
        self.no_vm_left(h)
        deletes = [c["argv"] for c in h.calls("gh") if "DELETE" in c["argv"]]
        self.assertTrue(deletes, out)

    def test_review3_leftovers_removed_at_start(self):
        """Review 3: VMs and offline runners left by an earlier crash (editsyn-runner-*) are
        removed before anything else; other VMs and runners are left alone."""
        h = self.harness(
            jobs=[],
            vms={"editsyn-runner-deadbeef": "stopped", "someone-elses-vm": "stopped"},
            runners=[{"id": 41, "name": "editsyn-runner-deadbeef", "status": "offline", "busy": False},
                     {"id": 42, "name": "other-runner", "status": "offline", "busy": False}],
        )
        self.assertEqual(h.main(), 0)
        self.assertEqual(h.state()["vms"], {"someone-elses-vm": "stopped"})
        self.assertEqual([r["id"] for r in h.state()["runners"]], [42])

    def test_review4_transient_api_errors_are_retried(self):
        """Review 4: a couple of failed GitHub calls don't end the script."""
        h = self.harness(jobs=[job("mac")], fail_runs=2)
        self.assertEqual(h.main(), 0)
        self.assertEqual(h.state()["jobs"][0]["status"], "completed")

    def test_review4_persistent_api_errors_end_the_script(self):
        """Review 4: GitHub failing every time ends the script with exit 1 and a reason."""
        h = self.harness(jobs=[job("mac")], fail_runs=1000)
        self.assertEqual(h.main(), 1)
        self.assertIn("giving up after 5 failed checks", h.output)
        self.assertEqual(h.tart("clone"), [])

    def test_review5_only_release_runs_of_this_repo_are_served(self):
        """Review 5: a job aimed at the label from another workflow, a pull request or a fork
        never starts a VM."""
        for meta in ({"path": ".github/workflows/evil.yml"}, {"event": "pull_request"},
                     {"head": "someone/fork"}):
            with self.subTest(meta=meta):
                tmp = Path(tempfile.mkdtemp(dir=self.tmp))
                h = Harness(tmp, runs={"5": meta}, jobs=[{"name": "x", "status": "queued", "run": 5}])
                self.assertEqual(h.main(), 0)
                self.assertEqual(h.tart("clone"), [])

    def test_review5_runner_given_a_foreign_job_is_stopped(self):
        """Review 5: when GitHub hands our runner a job that isn't a release job of this
        repository, the VM is stopped at once; the release job then gets a fresh VM."""
        h = self.harness(
            runs={"5": {"event": "pull_request"}, "1": {}},
            jobs=[{"name": "evil", "status": "queued", "run": 5, "hold": True}, job("mac")],
        )
        self.assertEqual(h.main("--verify-wait", "0.3"), 0)
        self.assertIn("isn't a release job", h.output)
        self.assertEqual(len(h.tart("clone")), 2)
        self.assertEqual(next(j for j in h.state()["jobs"] if j["name"] == "mac")["status"], "completed")
        self.no_vm_left(h)

    def test_image_is_pinned(self):
        """D4: the Sequoia Xcode image, pinned by digest."""
        self.assertRegex(mac_vm_runner.IMAGE,
                         r"^ghcr\.io/cirruslabs/macos-sequoia-xcode@sha256:[0-9a-f]{64}$")


if __name__ == "__main__":
    unittest.main()
