# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The package smoke test (packaging/release/smoke.py), against stub programs standing in
for EditSyn and ffprobe."""

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "release"))

import smoke  # noqa: E402

APP = """#!{python}
import os, sys
if sys.argv[1:] == ["--version"]:
    print("kdenlive {version}")
    sys.exit(0)
if sys.argv[1] == "--render":
    assert os.environ.get("QT_QPA_PLATFORM") == "offscreen"
    if {writes}:
        open(sys.argv[3], "wb").write(b"\\0" * 64)
    sys.exit({render_exit})
sys.exit(2)
"""

FFPROBE = """#!{python}
import json
print(json.dumps({report}))
"""


class SmokeTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)
        self.project = self.tmp / "test-mix.kdenlive"
        self.project.write_text("<mlt/>")
        self.work = self.tmp / "work"

    def program(self, name, text):
        path = self.tmp / name
        path.write_text(text)
        path.chmod(0o755)
        return path

    def run_smoke(self, version="0.1.0", writes=True, render_exit=0, duration="2.000000", video=True):
        app = self.program("kdenlive", APP.format(python=sys.executable, version=version, writes=writes, render_exit=render_exit))
        streams = [{"codec_type": "video"}] if video else [{"codec_type": "audio"}]
        report = {"streams": streams, "format": {"duration": duration}}
        ffprobe = self.program("ffprobe", FFPROBE.format(python=sys.executable, report=repr(report)))
        out = io.StringIO()
        argv = ["--app", str(app), "--version", "0.1.0", "--project", str(self.project),
                "--work", str(self.work), "--ffprobe", str(ffprobe)]
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            code = smoke.main(argv)
        return code, out.getvalue()

    def test_smoke_passes(self):
        code, output = self.run_smoke()
        self.assertEqual(code, 0, output)
        self.assertTrue((self.work / "smoke.mp4").is_file())

    def test_rp9_version_checked(self):
        code, output = self.run_smoke(version="0.1.1")
        self.assertEqual(code, 1)
        self.assertIn("version", output)
        self.assertIn("0.1.1", output)
        self.assertIn("0.1.0", output)

    def test_rp8_render_failure_fails(self):
        code, output = self.run_smoke(render_exit=1)
        self.assertEqual(code, 1)
        self.assertIn("render", output)

        code, output = self.run_smoke(writes=False)
        self.assertEqual(code, 1)
        self.assertIn("output", output)
        self.assertIn("smoke.mp4", output)

    def test_rp8_unplayable_output_fails(self):
        code, output = self.run_smoke(duration="0.000000")
        self.assertEqual(code, 1)
        self.assertIn("ffprobe", output)

        code, output = self.run_smoke(video=False)
        self.assertEqual(code, 1)
        self.assertIn("video stream", output)


if __name__ == "__main__":
    unittest.main()
