#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The test gate of /release: build, run the whole C++ suite and the packaging unit tests, and
pass only when every failure is on the known-failure list and every listed test still fails.
Standard library only.

Usage::

    run_suite.py [--build-dir DIR]     # default: <repo>/build; exit 0 only when the release may go on

EDITSYN_CRAFTENV names the Craft environment script (default ~/CraftRoot/craft/craftenv.sh).
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import xml.etree.ElementTree as ElementTree
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KNOWN_FILE = Path(__file__).resolve().parent / "known-failing-tests.txt"
JUNIT_NAME = "release-suite.xml"

# Serial on purpose: timelinepreviewtestb races under ctest -j (its preview chunks come back
# empty), and passes on its own. Craft's environment script changes the directory, hence the
# absolute build dir.
_CTEST = (
    'source "$EDITSYN_CRAFTENV" >/dev/null && cmake --build "$0" '
    '&& ctest --test-dir "$0" --output-junit "$0/' + JUNIT_NAME + '"'
)


@dataclass
class Verdict:
    """What the suite says about the release. ok only when nothing new failed, no listed test
    passed and every listed test ran."""

    ok: bool
    failed: list[str] = field(default_factory=list)  # failed and not listed
    known: list[str] = field(default_factory=list)  # failed and listed
    fixed: list[str] = field(default_factory=list)  # listed and passed
    missing: list[str] = field(default_factory=list)  # listed and not run


def read_known(text: str) -> dict[str, str]:
    """{test name: reason} from known-failing-tests.txt: one `name  # reason` per line; blank
    lines and lines starting with # are skipped."""
    known = {}
    for number, raw in enumerate(text.splitlines(), start=1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        name, _, reason = line.partition("#")
        name, reason = name.strip(), reason.strip()
        if not reason or not name or len(name.split()) != 1:
            raise ValueError(f"known-failing-tests.txt line {number}: expected 'name  # reason', got {raw!r}")
        known[name] = reason
    return known


def parse_junit(xml: str) -> dict[str, bool]:
    """{test name: passed} from ctest's --output-junit file."""
    results = {}
    for case in ElementTree.fromstring(xml).iter("testcase"):
        failed = case.find("failure") is not None or case.get("status") in ("fail", "notrun")
        results[case.get("name")] = not failed
    return results


def judge(results: dict[str, bool], known: dict[str, str]) -> Verdict:
    """Compare the suite's results with the known-failure list."""
    failed = [name for name, passed in results.items() if not passed and name not in known]
    known_failed = [name for name in known if results.get(name) is False]
    fixed = [name for name in known if results.get(name) is True]
    missing = [name for name in known if name not in results]
    return Verdict(not (failed or fixed or missing), failed, known_failed, fixed, missing)


def report(verdict: Verdict, known: dict[str, str] | None = None) -> str:
    """The verdict as the lines /release shows."""
    known = known or {}
    lines = []
    for name in verdict.known:
        reason = f": {known[name]}" if name in known else ""
        lines.append(f"known failure (listed in {KNOWN_FILE.name}) {name}{reason}")
    for name in verdict.failed:
        lines.append(f"FAILED {name}: not on the known-failure list, so the release stops")
    for name in verdict.fixed:
        lines.append(f"PASSED {name}, which is on the known-failure list: take it off {KNOWN_FILE.name}, then run again")
    for name in verdict.missing:
        lines.append(f"NOT RUN {name}, which is on the known-failure list: the suite no longer has it, take it off {KNOWN_FILE.name}")
    lines.append("test suite: OK for release" if verdict.ok else "test suite: the release stops here")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    """Command-line entry point; returns the exit code."""
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build")
    args = parser.parse_args(argv)
    build = args.build_dir.resolve()
    junit = build / JUNIT_NAME

    known = read_known(KNOWN_FILE.read_text(encoding="utf-8"))
    env = {**os.environ}
    env.setdefault("EDITSYN_CRAFTENV", str(Path.home() / "CraftRoot/craft/craftenv.sh"))
    if junit.exists():
        junit.unlink()
    subprocess.run(["bash", "-c", _CTEST, str(build)], cwd=ROOT, env=env)
    if not junit.exists():
        print(f"test suite: the build or ctest stopped before writing {junit}; the release stops here")
        return 1
    verdict = judge(parse_junit(junit.read_text(encoding="utf-8")), known)
    print(report(verdict, known), flush=True)

    unit = subprocess.run([sys.executable, "-m", "unittest", "discover", "-s", "packaging/tests"], cwd=ROOT)
    if unit.returncode != 0:
        print("packaging unit tests: FAILED, the release stops here")
        return 1
    return 0 if verdict.ok else 1


if __name__ == "__main__":
    sys.exit(main())
