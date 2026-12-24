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


def jobs_for(repo: str, label: str) -> tuple[int, int]:
    """(queued, running) jobs of the repository whose labels include label."""
    queued = running = 0
    for status in ("queued", "in_progress"):
        runs = gh_api(f"repos/{repo}/actions/runs?status={status}&per_page=100")
        for workflow_run in runs.get("workflow_runs", []):
            jobs = gh_api(f"repos/{repo}/actions/runs/{workflow_run['id']}/jobs?filter=latest&per_page=100")
            for job in jobs.get("jobs", []):
                if label not in job.get("labels", []):
                    continue
                if job["status"] == "queued":
                    queued += 1
                elif job["status"] == "in_progress":
                    running += 1
    return queued, running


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


def serve_one(repo: str, label: str, poll: float, runner_wait: float) -> None:
    """One VM, one single-use runner, one job; the VM and the runner are removed whatever
    happens, also on Ctrl-C."""
    name = VM_PREFIX + secrets.token_hex(4)
    jit = gh_api(
        "-X", "POST", f"repos/{repo}/actions/runners/generate-jitconfig",
        "-f", f"name={name}", "-F", "runner_group_id=1",
        "-f", f"labels[]={label}", "-f", "work_folder=_work",
    )
    runner_id = jit["runner"]["id"]
    config = jit["encoded_jit_config"]
    vm = runner = None
    created = False
    try:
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
        runner.stdin.write(config + "\n")
        runner.stdin.close()
        started = time.monotonic()
        took_job = False
        while runner.poll() is None:
            time.sleep(poll)
            if took_job or time.monotonic() - started < runner_wait:
                if not took_job and runner_busy(repo, runner_id):
                    took_job = True
                    say(f"{name}: running a job")
                continue
            busy = runner_busy(repo, runner_id)
            if busy:
                took_job = True
                say(f"{name}: running a job")
            elif busy is False and jobs_for(repo, label)[0] == 0:
                say(f"{name}: its job was taken elsewhere; giving the VM up")
                break
        say(f"{name}: done")
    finally:
        stop(runner)
        if created:
            run(["tart", "stop", name])
        stop(vm)
        if created:
            run(["tart", "delete", name])
        run(["gh", "api", "-X", "DELETE", f"repos/{repo}/actions/runners/{runner_id}"])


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
                        help="seconds a runner may wait for a job taken elsewhere")
    args = parser.parse_args(argv)
    if threading.current_thread() is threading.main_thread():
        signal.signal(signal.SIGTERM, interrupt)
    try:
        preflight(args.repo)
        idle_since = None
        while True:
            queued, running = jobs_for(args.repo, args.label)
            if queued:
                serve_one(args.repo, args.label, args.poll, args.runner_wait)
                idle_since = None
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
