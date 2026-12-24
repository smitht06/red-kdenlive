#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""Serve EditSyn's queued Mac CI jobs in throwaway Tart VMs on this Mac.

Run it by hand when the repository variable MAC_RUNNER names the VM label and a release is
waiting for its Mac jobs (dev-docs/releasing.md, "Mac builds on your own Mac (Tart VM)"):

    python3 packaging/ci/mac_vm_runner.py

For each queued job whose labels include the VM label it clones a fresh VM from the pinned
image, registers a single-use (JIT) runner for it with this Mac's gh login, lets that runner
take one job, then stops and deletes the VM and removes the runner. One VM at a time. The VM
gets softnet isolation (internet, but not the local network or this Mac) and no shared folder;
the only credential it receives is that job's single-use runner config, on stdin. It exits
once no job for the label has been queued or running for --idle-exit seconds.

Exit status: 0 when nothing is left to serve, 1 when the setup is incomplete, 130 when
interrupted (Ctrl-C is safe: the VM and the runner are removed first).
"""

from __future__ import annotations

import argparse
import json
import os
import secrets
import shutil
import signal
import stat
import subprocess
import sys
import threading
import time
from pathlib import Path

IMAGE = (
    "ghcr.io/cirruslabs/macos-sequoia-xcode"
    "@sha256:d25b1ba480166790c90326c33f9add68c745f38bad443db0bf803ddb50931f72"
)
CPUS = 8
MEMORY_MB = 16384
MIN_FREE_GIB = 100
RUNNER = "/Users/admin/actions-runner/run.sh"
AGENT_WAIT = 180  # seconds for a booted VM's guest agent to answer
REPO = "smitht06/red-kdenlive"
LABEL = "editsyn-tart"
VM_PREFIX = "editsyn-runner-"

# Inside the VM: the runner config arrives on stdin, never on the tart exec command line.
START_RUNNER = 'read -r c; exec ' + RUNNER + ' --jitconfig "$c"'

# Softnet blocks the host, which is also the DNS server the VM gets from DHCP: point every
# network service of the VM at public resolvers instead (the image's admin has passwordless sudo).
PUBLIC_DNS = "1.1.1.1 8.8.8.8"
SET_DNS = (
    'networksetup -listallnetworkservices | tail -n +2 | sed "s/^\\*//" | '
    'while IFS= read -r s; do sudo -n networksetup -setdnsservers "$s" ' + PUBLIC_DNS + '; done'
)


class SetupError(Exception):
    """The Mac isn't set up to run the VM; the message says how to fix it."""


def say(message: str) -> None:
    print(message, flush=True)


def run(args, **kwargs) -> subprocess.CompletedProcess:
    return subprocess.run(args, capture_output=True, text=True, **kwargs)


def gh_api(*args: str) -> dict:
    result = run(["gh", "api", *args])
    if result.returncode != 0:
        raise RuntimeError(f"gh api {args[0] if args else ''} failed: {result.stderr.strip()}")
    return json.loads(result.stdout or "null")


def tart_home() -> Path:
    return Path(os.environ.get("TART_HOME") or Path.home() / ".tart")


def free_gib(path: Path) -> float:
    """Free space of the volume that holds path, or of its nearest existing parent."""
    while not path.exists() and path != path.parent:
        path = path.parent
    return shutil.disk_usage(str(path)).free / 2**30


def softnet_ready() -> bool:
    path = shutil.which("softnet")
    if not path:
        return False
    info = os.stat(path)
    if info.st_uid == 0 and info.st_mode & stat.S_ISUID:
        return True
    return run(["sudo", "-n", path, "--help"]).returncode == 0


def preflight(repo: str) -> None:
    if not shutil.which("tart"):
        raise SetupError("Tart is not installed: brew install openai/tools/tart")
    if not shutil.which("gh") or run(["gh", "auth", "status"]).returncode != 0:
        raise SetupError("gh is not logged in: gh auth login")
    if run(["gh", "api", f"repos/{repo}/actions/runners", "--jq", ".total_count"]).returncode != 0:
        raise SetupError(
            f"gh can't manage the runners of {repo}: log in as its owner (gh auth login)"
        )
    if not softnet_ready():
        raise SetupError(
            "Tart's softnet needs root to isolate the VM. Once, in a terminal:\n"
            '  sudo chown root:wheel "$(which softnet)"\n'
            '  sudo chmod u+s "$(which softnet)"'
        )
    images = json.loads(run(["tart", "list", "--format", "json"]).stdout or "[]")
    if not any(entry.get("Name") == IMAGE for entry in images):
        free = free_gib(tart_home())
        if free < MIN_FREE_GIB:
            raise SetupError(
                f"pulling the VM image needs {MIN_FREE_GIB} GiB free on the disk holding "
                f"{tart_home()}; it has {free:.0f} GiB"
            )
        say(f"pulling {IMAGE} (about 64 GiB, once)")
        if subprocess.run(["tart", "pull", IMAGE]).returncode != 0:
            raise SetupError(f"tart pull {IMAGE} failed")


RELEASE_WORKFLOW = ".github/workflows/release.yml"
RELEASE_EVENTS = ("push", "workflow_dispatch")
MAX_EMPTY_VMS = 3  # VMs in a row whose runner took no job before the script gives up
MAX_FAILED_CHECKS = 5  # GitHub or Tart failures in a row before the script gives up
CAUGHT = (RuntimeError, subprocess.CalledProcessError, json.JSONDecodeError, OSError, KeyError)


def release_runs(repo: str):
    """Running or queued runs of release.yml in this repository, started by a push or by hand.
    Jobs of other workflows, pull requests and forks never reach a VM, whatever their labels."""
    for status in ("queued", "in_progress"):
        runs = gh_api(f"repos/{repo}/actions/runs?status={status}&per_page=100")
        for workflow_run in runs.get("workflow_runs", []):
            if (workflow_run.get("path") == RELEASE_WORKFLOW
                    and workflow_run.get("event") in RELEASE_EVENTS
                    and (workflow_run.get("head_repository") or {}).get("full_name") == repo):
                yield workflow_run


def release_jobs(repo: str, label: str) -> list[dict]:
    jobs = []
    for workflow_run in release_runs(repo):
        listed = gh_api(f"repos/{repo}/actions/runs/{workflow_run['id']}/jobs?filter=latest&per_page=100")
        jobs += [job for job in listed.get("jobs", []) if label in job.get("labels", [])]
    return jobs


def jobs_for(repo: str, label: str) -> tuple[int, int]:
    """(queued, running) release jobs of the repository whose labels include label."""
    jobs = release_jobs(repo, label)
    return (sum(job["status"] == "queued" for job in jobs),
            sum(job["status"] == "in_progress" for job in jobs))


def runner_busy(repo: str, runner_id: int) -> bool | None:
    """True or False while GitHub lists the runner, None once it's gone."""
    result = run(["gh", "api", f"repos/{repo}/actions/runners/{runner_id}"])
    if result.returncode != 0:
        return None
    return bool(json.loads(result.stdout).get("busy"))


def stop(proc: subprocess.Popen | None) -> None:
    if proc and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


def quietly(step, *args) -> None:
    """One cleanup step: a failure is reported and the next step still runs."""
    try:
        step(*args)
    except Exception as error:  # noqa: BLE001 - cleanup goes on whatever failed
        say(f"cleanup: {error}")


SIGNALS = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)


def remove(repo: str, name: str, runner_id: int | None, runner, vm, created: bool) -> None:
    """Stop and delete the VM and remove its runner. Signals wait until it's done, so a
    second Ctrl-C can't leave the VM or the runner behind."""
    signal.pthread_sigmask(signal.SIG_BLOCK, SIGNALS)
    try:
        quietly(stop, runner)
        if created:
            quietly(run, ["tart", "stop", name])
        quietly(stop, vm)
        if created:
            quietly(run, ["tart", "delete", name])
        if runner_id is not None:
            quietly(run, ["gh", "api", "-X", "DELETE", f"repos/{repo}/actions/runners/{runner_id}"])
    finally:
        signal.pthread_sigmask(signal.SIG_UNBLOCK, SIGNALS)


def remove_leftovers(repo: str) -> None:
    """VMs and offline runners named editsyn-runner-*, left by a run that was killed."""
    for entry in json.loads(run(["tart", "list", "--format", "json"]).stdout or "[]"):
        name = entry.get("Name", "")
        if name.startswith(VM_PREFIX):
            say(f"removing {name}, left by an earlier run")
            run(["tart", "stop", name])
            run(["tart", "delete", name])
    for runner in gh_api(f"repos/{repo}/actions/runners?per_page=100").get("runners", []):
        if runner.get("name", "").startswith(VM_PREFIX) and runner.get("status") != "online":
            run(["gh", "api", "-X", "DELETE", f"repos/{repo}/actions/runners/{runner['id']}"])


def serve_one(repo: str, label: str, poll: float, runner_wait: float,
              done_grace: float, verify_wait: float) -> bool:
    """One VM, one single-use runner, one job; the VM and the runner are removed whatever
    happens, also on Ctrl-C. True when the runner took a job."""
    name = VM_PREFIX + secrets.token_hex(4)
    vm = runner = runner_id = None
    created = took_job = False
    try:
        jit = gh_api(
            "-X", "POST", f"repos/{repo}/actions/runners/generate-jitconfig",
            "-f", f"name={name}", "-F", "runner_group_id=1",
            "-f", f"labels[]={label}", "-f", "work_folder=_work",
        )
        runner_id = jit["runner"]["id"]
        say(f"{name}: cloning a fresh VM")
        if run(["tart", "clone", IMAGE, name]).returncode != 0:
            raise RuntimeError(f"tart clone failed for {name}")
        created = True
        run(["tart", "set", name, "--cpu", str(CPUS), "--memory", str(MEMORY_MB)], check=True)
        vm = subprocess.Popen(
            ["tart", "run", name, "--no-graphics", "--net-softnet"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        deadline = time.monotonic() + AGENT_WAIT
        while run(["tart", "exec", name, "true"]).returncode != 0:
            if vm.poll() is not None:
                raise RuntimeError(f"{name}: the VM stopped while booting")
            if time.monotonic() > deadline:
                raise RuntimeError(f"{name}: no answer from the VM's guest agent in {AGENT_WAIT} s")
            time.sleep(poll)
        if run(["tart", "exec", name, "/bin/bash", "-c", SET_DNS]).returncode != 0:
            raise RuntimeError(f"{name}: could not set the VM's DNS servers")
        say(f"{name}: runner started, waiting for its job")
        runner = subprocess.Popen(
            ["tart", "exec", "-i", name, "/bin/bash", "-c", START_RUNNER],
            stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, text=True,
        )
        runner.stdin.write(jit.pop("encoded_jit_config") + "\n")
        runner.stdin.close()
        started = time.monotonic()
        busy_since = gone_since = None
        verified = False
        while runner.poll() is None:
            time.sleep(poll)
            busy = runner_busy(repo, runner_id)
            now = time.monotonic()
            # Its job, among this repository's release jobs (GitHub names the runner on it).
            try:
                mine = not verified and any(
                    job.get("runner_name") == name for job in release_jobs(repo, label))
            except CAUGHT:
                mine = False  # a failed check never ends a running job; the next one decides
            if (busy or mine) and not took_job:
                took_job, busy_since = True, now
                say(f"{name}: running a job")
            if took_job and not verified:
                # Anything else GitHub routed to the label is stopped with the VM.
                if mine:
                    verified = True
                elif now - busy_since >= verify_wait:
                    say(f"{name}: the job it was given isn't a release job of {repo}; stopping it")
                    break
            if busy is None:
                gone_since = gone_since or now
                if now - gone_since >= done_grace:
                    break  # GitHub removed the single-use runner: its job is over
            else:
                gone_since = None  # a failed lookup is not a removed runner
            if not took_job and now - started >= runner_wait:
                say(f"{name}: no job reached its runner in {runner_wait:.0f} s; giving the VM up")
                break
        say(f"{name}: done")
    finally:
        remove(repo, name, runner_id, runner, vm, created)
    return took_job


def interrupt(signum, frame):
    raise KeyboardInterrupt


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--repo", default=REPO)
    parser.add_argument("--label", default=LABEL)
    parser.add_argument("--idle-exit", type=float, default=300,
                        help="exit after this many seconds with no job for the label")
    parser.add_argument("--poll", type=float, default=20, help="seconds between checks")
    parser.add_argument("--runner-wait", type=float, default=600,
                        help="seconds a VM's runner may wait for a job before the VM is given up")
    parser.add_argument("--done-grace", type=float, default=60,
                        help="seconds to wait for the VM once GitHub has removed its runner")
    parser.add_argument("--verify-wait", type=float, default=60,
                        help="seconds to find the runner's job among the release jobs")
    args = parser.parse_args(argv)
    if threading.current_thread() is threading.main_thread():
        signal.signal(signal.SIGTERM, interrupt)
        signal.signal(signal.SIGHUP, interrupt)
    try:
        preflight(args.repo)
        remove_leftovers(args.repo)
        idle_since = None
        empty_vms = failed_checks = 0
        while True:
            try:
                queued, running = jobs_for(args.repo, args.label)
                if queued:
                    took = serve_one(args.repo, args.label, args.poll, args.runner_wait,
                                     args.done_grace, args.verify_wait)
                    empty_vms = 0 if took else empty_vms + 1
                    if empty_vms >= MAX_EMPTY_VMS:
                        print(f"error: no runner took a job in {MAX_EMPTY_VMS} VMs in a row; "
                              "check the VM's network and GitHub's status", file=sys.stderr)
                        return 1
                    idle_since = None
                    failed_checks = 0
                    continue
                failed_checks = 0
            except CAUGHT as error:
                failed_checks += 1
                say(f"check failed ({failed_checks}/{MAX_FAILED_CHECKS}): {error}")
                if failed_checks >= MAX_FAILED_CHECKS:
                    print(f"error: giving up after {MAX_FAILED_CHECKS} failed checks in a row",
                          file=sys.stderr)
                    return 1
                time.sleep(args.poll)
                continue
            if running:
                idle_since = None
            elif idle_since is None:
                idle_since = time.monotonic()
            elif time.monotonic() - idle_since >= args.idle_exit:
                say(f"no Mac job waiting for {args.label}")
                return 0
            time.sleep(args.poll)
    except SetupError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        say("interrupted: the VM and its runner were removed")
        return 130


if __name__ == "__main__":
    sys.exit(main())
