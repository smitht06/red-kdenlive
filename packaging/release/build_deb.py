#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The Linux .deb, from the AppDir that packaging/ci/build-linux.sh extracts from Craft's
AppImage: the AppDir in /opt/editsyn, the /usr/bin/editsyn launcher, a desktop entry and
hicolor icons under EditSyn's own app id, so it installs next to a distribution's Kdenlive.
No maintainer scripts: removing or purging the package never touches the kdenliverc and
kdenlive data folders EditSyn shares with Kdenlive. Ported from red-chattersyn's
scripts/build_deb.py. Standard library only; building the .deb needs dpkg-deb.

    build_deb.py APPDIR VERSION OUT_DIR    # makes OUT_DIR/editsyn-VERSION-linux-x86_64.deb
"""

from __future__ import annotations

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


def build_staging(appdir: Path, version: str, staging: Path) -> None:
    """Assemble the dpkg-deb tree in STAGING (replaced if it exists). Pure Python, so the
    tests run without dpkg."""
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

    apps = share / "applications"
    apps.mkdir(parents=True)
    shutil.copyfile(LINUX / f"{APP_ID}.desktop", apps / f"{APP_ID}.desktop")

    for size in HICOLOR_SIZES:
        icons = share / "icons" / "hicolor" / f"{size}x{size}" / "apps"
        icons.mkdir(parents=True)
        shutil.copyfile(ROOT / "data" / "icons" / f"{size}-apps-kdenlive.png", icons / f"{APP_ID}.png")


def main(argv: list[str] | None = None) -> int:
    """Command-line entry point; returns the exit code."""
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 3:
        print(__doc__.strip().splitlines()[-1].strip(), file=sys.stderr)
        return 2
    appdir, version, out = Path(args[0]), args[1], Path(args[2])
    out.mkdir(parents=True, exist_ok=True)
    staging = out / "deb-staging"
    build_staging(appdir, version, staging)
    deb = deb_path(out, version)
    if deb.exists():
        deb.unlink()
    # xz: smaller than dpkg's default for the bundled libraries, which every user downloads
    # (the apt repository redirects to the GitHub release asset).
    ret = subprocess.run(["dpkg-deb", "--build", "--root-owner-group", "-Zxz", str(staging), str(deb)]).returncode
    if ret == 0:
        print(f"built {deb}")
    return ret


if __name__ == "__main__":
    sys.exit(main())
