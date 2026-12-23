#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""Smoke-test an installed EditSyn package without a display: it must report the expected
version, render the test project with the command-line render mode, and the result must be
a video ffprobe can read. A package missing an MLT plugin or an FFmpeg library fails here,
before anything is published. Exits 1 naming the failed check. Standard library only.

    smoke.py --app BIN --version V --project P --work DIR --ffprobe F
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

RENDER_TIMEOUT = 300  # seconds; the test project renders in a few on a CI runner


def offscreen_env() -> dict:
    env = dict(os.environ)
    env["QT_QPA_PLATFORM"] = "offscreen"
    return env


def check_version(app: Path, expected: str, run=subprocess.run) -> str | None:
    """None if the last word `APP --version` prints is EXPECTED, else the problem."""
    try:
        proc = run([str(app), "--version"], capture_output=True, text=True, timeout=60, env=offscreen_env())
    except subprocess.TimeoutExpired:
        return "version: --version did not finish within 60 s"
    words = proc.stdout.split()
    reported = words[-1] if words else ""
    if proc.returncode != 0 or reported != expected:
        return f"version: expected {expected}, the app reported {reported or 'nothing'} (exit {proc.returncode})"
    return None


def check_render(app: Path, project: Path, output: Path, run=subprocess.run) -> str | None:
    """None if `APP --render PROJECT OUTPUT` exits 0 in time and leaves a non-empty file."""
    try:
        proc = run([str(app), "--render", str(project), str(output)], timeout=RENDER_TIMEOUT, env=offscreen_env())
    except subprocess.TimeoutExpired:
        return f"render: did not finish within {RENDER_TIMEOUT} s"
    if proc.returncode != 0:
        return f"render: {app} --render exited {proc.returncode}"
    if not output.is_file() or output.stat().st_size == 0:
        return f"output: the render left no file at {output}, or an empty one"
    return None


def check_video(ffprobe: Path, output: Path, run=subprocess.run) -> str | None:
    """None if ffprobe finds a video stream and a duration above 0 in OUTPUT."""
    proc = run(
        [str(ffprobe), "-v", "error", "-print_format", "json", "-show_format", "-show_streams", str(output)],
        capture_output=True, text=True, timeout=60,
    )
    if proc.returncode != 0:
        return f"ffprobe: could not read {output} (exit {proc.returncode}): {proc.stderr.strip()}"
    report = json.loads(proc.stdout or "{}")
    if not any(s.get("codec_type") == "video" for s in report.get("streams", [])):
        return f"ffprobe: no video stream in {output}"
    try:
        duration = float(report.get("format", {}).get("duration", 0))
    except ValueError:
        duration = 0.0
    if duration <= 0:
        return f"ffprobe: {output} has no duration"
    return None


def smoke(app: Path, version: str, project: Path, work: Path, ffprobe: Path, run=subprocess.run) -> str | None:
    """The first failed check, or None when the package passes."""
    work.mkdir(parents=True, exist_ok=True)
    output = work / "smoke.mp4"
    if output.exists():
        output.unlink()
    return (check_version(app, version, run)
            or check_render(app, project, output, run)
            or check_video(ffprobe, output, run))


def main(argv: list[str] | None = None, *, run=subprocess.run) -> int:
    """Command-line entry point; returns the exit code."""
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--app", type=Path, required=True, help="the installed EditSyn binary")
    parser.add_argument("--version", required=True, help="the version the package must report")
    parser.add_argument("--project", type=Path, required=True, help="the project to render")
    parser.add_argument("--work", type=Path, required=True, help="where the render goes")
    parser.add_argument("--ffprobe", type=Path, required=True, help="the bundled ffprobe")
    args = parser.parse_args(argv)
    problem = smoke(args.app, args.version, args.project, args.work, args.ffprobe, run)
    if problem:
        print(f"smoke test failed: {problem}", file=sys.stderr)
        return 1
    print(f"smoke test passed: {args.app} reports {args.version} and renders {args.project}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
