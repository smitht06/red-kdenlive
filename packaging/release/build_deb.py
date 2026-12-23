#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The Linux .deb, from the AppDir that packaging/ci/build-linux.sh extracts from Craft's
AppImage: the AppDir in /opt/editsyn, the /usr/bin/editsyn launcher, a desktop entry and
hicolor icons under EditSyn's own app id, so it installs next to a distribution's Kdenlive.
No maintainer scripts: removing or purging the package never touches the kdenliverc and
kdenlive data folders EditSyn shares with Kdenlive. Ported from red-chattersyn's
scripts/build_deb.py. Standard library only; building the .deb needs dpkg-deb.

    build_deb.py APPDIR VERSION OUT_DIR [--licences DIR]

makes OUT_DIR/editsyn-VERSION-linux-x86_64.deb; DIR is licences.py's output.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

from release_tools import debian_version

ROOT = Path(__file__).resolve().parents[2]
LINUX = ROOT / "packaging" / "linux"
APP_ID = "io.github.smitht06.EditSyn"
HICOLOR_SIZES = (16, 22, 32, 48, 64, 128, 256, 512)


def deb_path(out: Path, version: str) -> Path:
    """The release asset's name; release candidates keep the rc form (0.1.1rc1)."""
    return out / f"editsyn-{version}-linux-x86_64.deb"


def open_to_everyone(root: Path) -> None:
    """Folders 0755, executables 0755, other files 0644, as Debian policy has them; links are
    left alone. AppImage extraction leaves the AppDir's folders 0700, which, installed as
    root, would lock every other user out of /opt/editsyn."""
    for dirpath, _, filenames in os.walk(root):
        Path(dirpath).chmod(0o755)
        for name in filenames:
            path = Path(dirpath) / name
            if not path.is_symlink():
                path.chmod(0o755 if path.stat().st_mode & 0o111 else 0o644)


def build_staging(appdir: Path, version: str, staging: Path, licences: Path | None = None) -> None:
    """Assemble the dpkg-deb tree in STAGING (replaced if it exists), with licences.py's
    output from LICENCES. Pure Python, so the tests run without dpkg."""
    if not (appdir / "AppRun").is_file():
        raise FileNotFoundError(f"{appdir / 'AppRun'} missing: extract the AppImage first")
    if staging.exists():
        shutil.rmtree(staging)

    debian = staging / "DEBIAN"
    debian.mkdir(parents=True)
    control = (LINUX / "control").read_text().replace("__VERSION__", debian_version(version))
    (debian / "control").write_text(control)
    debian.chmod(0o755)
    (debian / "control").chmod(0o644)

    # symlinks=True keeps the AppDir's library symlinks as links, not copies
    shutil.copytree(appdir, staging / "opt" / "editsyn", symlinks=True)

    bin_dir = staging / "usr" / "bin"
    bin_dir.mkdir(parents=True)
    shutil.copyfile(LINUX / "editsyn", bin_dir / "editsyn")
    (bin_dir / "editsyn").chmod(0o755)

    share = staging / "usr" / "share"
    # Debian policy: the package's licence as /usr/share/doc/<package>/copyright
    doc = share / "doc" / "editsyn"
    doc.mkdir(parents=True)
    shutil.copyfile(ROOT / "COPYING", doc / "copyright")
    if licences is not None:
        # The files live in /opt/editsyn: Docker's Debian and Ubuntu images drop
        # /usr/share/doc/* on install (dpkg path-exclude), the link keeps Debian's place.
        shutil.copytree(licences, staging / "opt" / "editsyn" / "licences")
        (doc / "licences").symlink_to("/opt/editsyn/licences")
    open_to_everyone(staging / "opt" / "editsyn")

    apps = share / "applications"
    apps.mkdir(parents=True)
    shutil.copyfile(LINUX / f"{APP_ID}.desktop", apps / f"{APP_ID}.desktop")

    for size in HICOLOR_SIZES:
        icons = share / "icons" / "hicolor" / f"{size}x{size}" / "apps"
        icons.mkdir(parents=True)
        shutil.copyfile(ROOT / "data" / "icons" / f"{size}-apps-kdenlive.png", icons / f"{APP_ID}.png")


def main(argv: list[str] | None = None, *, run=subprocess.run) -> int:
    """Command-line entry point; returns the exit code."""
    parser = argparse.ArgumentParser(description="Build EditSyn's .deb from the extracted AppImage.")
    parser.add_argument("appdir", type=Path)
    parser.add_argument("version")
    parser.add_argument("out", type=Path)
    parser.add_argument("--licences", type=Path, help="licences.py's output, shipped in /opt/editsyn/licences")
    args = parser.parse_args(argv)
    args.out.mkdir(parents=True, exist_ok=True)
    staging = args.out / "deb-staging"
    build_staging(args.appdir, args.version, staging, licences=args.licences)
    deb = deb_path(args.out, args.version)
    if deb.exists():
        deb.unlink()
    # xz: smaller than dpkg's default for the bundled libraries, which every user downloads
    # (the apt repository redirects to the GitHub release asset).
    ret = run(["dpkg-deb", "--build", "--root-owner-group", "-Zxz", str(staging), str(deb)]).returncode
    if ret == 0:
        print(f"built {deb}")
    return ret

if __name__ == "__main__":
    sys.exit(main())
