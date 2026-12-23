# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The Linux .deb's staging tree (packaging/release/build_deb.py), built from a fake AppDir.
dpkg-deb never runs here."""

import contextlib
import io
import os
import re
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "release"))

import build_deb  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
APP_ID = "io.github.smitht06.EditSyn"
SIZES = (16, 22, 32, 48, 64, 128, 256, 512)


def desktop_value(text: str, key: str) -> str:
    """The value of KEY in the [Desktop Entry] group of a desktop file."""
    group = None
    for line in text.splitlines():
        if line.startswith("["):
            group = line
        elif group == "[Desktop Entry]" and line.startswith(key + "="):
            return line[len(key) + 1:]
    raise KeyError(key)


class StagingTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)
        self.appdir = self.tmp / "appdir"
        (self.appdir / "usr" / "bin").mkdir(parents=True)
        (self.appdir / "AppRun").write_text("#!/bin/sh\n")
        (self.appdir / "AppRun").chmod(0o755)
        (self.appdir / "usr" / "bin" / "kdenlive").write_bytes(b"\x7fELF")
        (self.appdir / "usr" / "lib").mkdir()
        (self.appdir / "usr" / "lib" / "libfoo.so.1").write_bytes(b"\x7fELF")
        (self.appdir / "usr" / "lib" / "libfoo.so").symlink_to("libfoo.so.1")

    def stage(self, version="0.1.0") -> Path:
        staging = self.tmp / "staging"
        build_deb.build_staging(self.appdir, version, staging)
        return staging

    def test_rp6_command_menu_and_icon(self):
        staging = self.stage()
        self.assertTrue((staging / "opt" / "editsyn" / "AppRun").is_file())
        self.assertTrue((staging / "opt" / "editsyn" / "usr" / "lib" / "libfoo.so").is_symlink())

        launcher = staging / "usr" / "bin" / "editsyn"
        self.assertIn('exec /opt/editsyn/AppRun "$@"', launcher.read_text())
        self.assertTrue(launcher.stat().st_mode & stat.S_IXOTH)

        desktop = (staging / "usr" / "share" / "applications" / f"{APP_ID}.desktop").read_text()
        kdenlive = (ROOT / "data" / "org.kde.kdenlive.desktop").read_text()
        self.assertEqual(desktop_value(desktop, "Name"), "EditSyn")
        self.assertEqual(desktop_value(desktop, "Exec"), "editsyn %F")
        self.assertEqual(desktop_value(desktop, "Icon"), APP_ID)
        self.assertEqual(desktop_value(desktop, "MimeType"), desktop_value(kdenlive, "MimeType"))

        for size in SIZES:
            icon = staging / "usr" / "share" / "icons" / "hicolor" / f"{size}x{size}" / "apps" / f"{APP_ID}.png"
            source = ROOT / "data" / "icons" / f"{size}-apps-kdenlive.png"
            self.assertEqual(icon.read_bytes(), source.read_bytes(), size)

        control = (staging / "DEBIAN" / "control").read_text()
        self.assertIn("Package: editsyn\n", control)
        self.assertIn("Version: 0.1.0\n", control)
        self.assertIn("Architecture: amd64\n", control)
        self.assertNotIn("__", control)
        depends = [line for line in control.splitlines() if line.startswith("Depends: ")]
        self.assertEqual(len(depends), 1)
        self.assertTrue(depends[0].startswith("Depends: libc6 (>= 2.34)"), depends[0])

        copyright_file = staging / "usr" / "share" / "doc" / "editsyn" / "copyright"
        self.assertEqual(copyright_file.read_text(), (ROOT / "COPYING").read_text())

    def test_rp8_opt_editsyn_open_to_every_user(self):
        """AppImage extraction leaves the AppDir's folders 0700; installed as root, they locked
        every other user out (CI run 51434471110: /usr/bin/editsyn exited 126). Folders become
        0755, executables 0755, other files 0644; links stay links."""
        lib = self.appdir / "usr" / "lib" / "libfoo.so.1"
        kdenlive = self.appdir / "usr" / "bin" / "kdenlive"
        kdenlive.chmod(0o700)
        lib.chmod(0o600)
        for folder in (self.appdir / "usr" / "lib", self.appdir / "usr" / "bin", self.appdir / "usr", self.appdir):
            folder.chmod(0o700)
        opt = self.stage() / "opt" / "editsyn"
        for dirpath, dirnames, _ in os.walk(opt):
            for folder in [Path(dirpath)] + [Path(dirpath) / d for d in dirnames if not (Path(dirpath) / d).is_symlink()]:
                self.assertEqual(stat.S_IMODE(folder.stat().st_mode), 0o755, folder)
        self.assertEqual(stat.S_IMODE((opt / "usr" / "bin" / "kdenlive").stat().st_mode), 0o755)
        self.assertEqual(stat.S_IMODE((opt / "AppRun").stat().st_mode), 0o755)
        self.assertEqual(stat.S_IMODE((opt / "usr" / "lib" / "libfoo.so.1").stat().st_mode), 0o644)
        self.assertTrue((opt / "usr" / "lib" / "libfoo.so").is_symlink())

    def test_rp8_depends_cover_libraries_left_to_the_system(self):
        """The libraries the bundle links but does not carry come from the Depends line: on a
        clean Ubuntu 24.04, CI run 51425302556's ldd check found libOpenGL.so.0 (Qt's OpenGL
        users) and libXcursor.so.1 (KDE's cursor thumbnailer) missing."""
        control = (self.stage() / "DEBIAN" / "control").read_text()
        depends = re.search(r"^Depends: (.*)$", control, re.M).group(1)
        names = {alt.split()[0] for item in depends.split(",") for alt in item.split("|")}
        for package in ("libopengl0", "libxcursor1"):
            self.assertIn(package, names)

    def test_rp7_no_file_a_distro_kdenlive_owns(self):
        staging = self.stage()
        allowed_files = {
            "usr/bin/editsyn",
            f"usr/share/applications/{APP_ID}.desktop",
        } | {f"usr/share/icons/hicolor/{s}x{s}/apps/{APP_ID}.png" for s in SIZES}
        paths = []
        for dirpath, dirnames, filenames in os.walk(staging):
            for name in filenames + [d for d in dirnames if (Path(dirpath) / d).is_symlink()]:
                paths.append((Path(dirpath) / name).relative_to(staging).as_posix())
        self.assertTrue(paths)
        for path in paths:
            if path.startswith(("DEBIAN/", "opt/editsyn/", "usr/share/doc/editsyn/")):
                continue
            self.assertIn(path, allowed_files)

    def test_rp17_purge_keeps_user_settings(self):
        staging = self.stage()
        self.assertEqual(sorted(os.listdir(staging / "DEBIAN")), ["control"])

    def test_rc_version(self):
        staging = self.stage("0.1.1rc1")
        self.assertIn("Version: 0.1.1~rc1\n", (staging / "DEBIAN" / "control").read_text())
        out = self.tmp / "out"
        self.assertEqual(build_deb.deb_path(out, "0.1.1rc1"), out / "editsyn-0.1.1rc1-linux-x86_64.deb")

    def test_restaging_starts_clean(self):
        staging = self.stage()
        (staging / "stale.txt").write_text("old")
        self.stage("0.2.0")
        self.assertFalse((staging / "stale.txt").exists())

    def test_rp10_licences_in_opt_and_doc(self):
        licences = self.tmp / "licences"
        licences.mkdir()
        (licences / "THIRD-PARTY-NOTICES.txt").write_text("libs/mlt  7.30.0  LGPL-2.1-or-later\n")
        (licences / "EditSyn-COPYING.txt").write_text("GPL\n")
        staging = self.tmp / "staging"
        build_deb.build_staging(self.appdir, "0.1.0", staging, licences=licences)
        # in /opt/editsyn: Docker's ubuntu images drop /usr/share/doc/* on install
        shipped = staging / "opt" / "editsyn" / "licences"
        self.assertEqual((shipped / "THIRD-PARTY-NOTICES.txt").read_text(), "libs/mlt  7.30.0  LGPL-2.1-or-later\n")
        self.assertTrue((shipped / "EditSyn-COPYING.txt").is_file())
        doc = staging / "usr" / "share" / "doc" / "editsyn" / "licences"
        self.assertTrue(doc.is_symlink())
        self.assertEqual(os.readlink(doc), "/opt/editsyn/licences")

    def test_cli_builds_the_deb_with_xz(self):
        licences = self.tmp / "licences"
        licences.mkdir()
        (licences / "THIRD-PARTY-NOTICES.txt").write_text("notices\n")
        out = self.tmp / "out"
        calls = []

        def fake_run(cmd, **kwargs):
            calls.append(cmd)
            self.assertTrue((Path(cmd[-2]) / "opt" / "editsyn" / "licences" / "THIRD-PARTY-NOTICES.txt").is_file())
            return subprocess.CompletedProcess(cmd, 0)

        with contextlib.redirect_stdout(io.StringIO()):
            code = build_deb.main([str(self.appdir), "0.1.0", str(out), "--licences", str(licences)], run=fake_run)
        self.assertEqual(code, 0)
        self.assertEqual(calls[0][:4], ["dpkg-deb", "--build", "--root-owner-group", "-Zxz"])
        self.assertEqual(calls[0][-1], str(out / "editsyn-0.1.0-linux-x86_64.deb"))

    def test_missing_appdir_is_named(self):
        with self.assertRaisesRegex(FileNotFoundError, "AppRun"):
            build_deb.build_staging(self.tmp / "missing", "0.1.0", self.tmp / "staging")


def craft_pins(script: str) -> dict:
    """The CraftMaster (and any craft-ci) URL and revision a build script pins."""
    return dict(re.findall(r"^(CRAFTMASTER_URL|CRAFTMASTER_REV|CRAFT_CI_URL|CRAFT_CI_REV)=(\S+)$", script, re.M))


class BuildScriptTest(unittest.TestCase):
    def test_linux_and_mac_builds_pin_the_same_craft(self):
        ci = ROOT / "packaging" / "ci"
        mac = craft_pins((ci / "build-macos.sh").read_text())
        linux = craft_pins((ci / "build-linux.sh").read_text())
        # invent.kde.org refuses GitHub's runners: CraftMaster comes from KDE's GitHub mirror,
        # and craft-ci (no mirror) is replaced by packaging/craft/CraftConfig.ini.
        self.assertEqual(sorted(mac), ["CRAFTMASTER_REV", "CRAFTMASTER_URL"])
        self.assertEqual(mac["CRAFTMASTER_URL"], "https://github.com/KDE/craftmaster.git")
        self.assertRegex(mac["CRAFTMASTER_REV"], r"^[0-9a-f]{40}$")
        self.assertEqual(linux, mac)
        self.assertNotEqual(craft_pins("CRAFTMASTER_REV=" + "0" * 40 + "\n"), mac)


if __name__ == "__main__":
    unittest.main()
