#!/usr/bin/env bash
# Build EditSyn's Linux AppDir the way KDE's CI builds Kdenlive's AppImage: KDE Craft
# with KDE's prebuilt cache, driven by CraftMaster and KDE's craft-ci settings
# (gitlab-templates/blocks/linux-base.yml; the settings are in packaging/craft/CraftConfig.ini),
# building this checkout through the
# editsyn/editsyn blueprint. Runs inside KDE's AlmaLinux 9 image (glibc 2.34), built
# from KDE's recipe in packaging/ci/alma9 (KDE's registry refuses GitHub's runners).
#
#   packaging/ci/build-linux.sh SRC WORK
#
# SRC is the EditSyn checkout, WORK an empty scratch folder. Leaves the extracted
# AppImage in WORK/out/appdir and the licences in WORK/out/licences;
# packaging/release/build_deb.py --licences turns them into the .deb.
set -euo pipefail

if [ $# -ne 2 ]; then
    echo "usage: $0 SRC WORK" >&2
    exit 2
fi
SRC=$(cd "$1" && pwd -P)
mkdir -p "$2"
WORK=$(cd "$2" && pwd -P)
PYTHON=${PYTHON:-python3.11}

# The same pin as build-macos.sh; move them together.
CRAFTMASTER_URL=https://github.com/KDE/craftmaster.git
CRAFTMASTER_REV=8a19d8fcab223b8b27126d98a46ed824b5948665

export LANG=en_US.UTF-8

# KDE's servers (invent.kde.org) refuse GitHub's runners: every clone of KDE's packaging
# repositories, by this script, CraftMaster or Craft (Craft, its blueprints), comes from KDE's
# GitHub mirror instead. Set in the environment, so no git config file changes.
export GIT_CONFIG_COUNT=1
export GIT_CONFIG_KEY_0=url.https://github.com/KDE/.insteadOf
export GIT_CONFIG_VALUE_0=https://invent.kde.org/packaging/
# appimagetool checks the AppStream metadata with appstreamcli, which also fetches every link
# in it; the invent.kde.org ones answer this runner 403 and would fail the package step.
# AS_VALIDATE_NONET skips only the link checks; the rest of the metadata is still checked.
export AS_VALIDATE_NONET=1

clone_pinned() { # URL DIR REV
    if [ ! -d "$2/.git" ]; then
        git clone --quiet "$1" "$2"
    fi
    git -C "$2" fetch --quiet origin
    git -C "$2" checkout --quiet --detach "$3"
}
clone_pinned "$CRAFTMASTER_URL" "$WORK/craftmaster" "$CRAFTMASTER_REV"

# --targets: KDE writes --target, which only works through argparse's prefix matching.
craftmaster() {
    "$PYTHON" "$WORK/craftmaster/CraftMaster.py" \
        --config "$SRC/packaging/craft/CraftConfig.ini" \
        --config-override "$SRC/packaging/craft/editsyn.ini" \
        --variables "EditSynSrc=$SRC" \
        --targets linux-64-gcc "$@"
}

# explicitly set PKG_CONFIG_PATH, so /opt/rh/gcc-toolset-14/enable will append it to its own path
PKG_CONFIG_PATH=$(/usr/bin/pkg-config --variable pc_path pkg-config)
export PKG_CONFIG_PATH
# Make the compiler available (the enable script reads unset variables)
set +u
# shellcheck disable=SC1091
source /opt/rh/gcc-toolset-14/enable
set -u

# Set up craft settings and blueprint settings
craftmaster --setup
# Get Craft itself ready
craftmaster -c -i --options virtual.ignored=True --update craft
# Install all of our dependencies
craftmaster -c --install-deps editsyn
# Build the actual application
craftmaster -c --no-cache --options "editsyn.srcDir=$SRC" editsyn
# Ensure the tools needed to conduct packaging are installed
craftmaster -c -i --update linuxdeploy
# Package it up!
craftmaster -c --package --options "editsyn.srcDir=$SRC" editsyn

packageDir=$(craftmaster -c -q --get "packageDestinationDir()" virtual/base | tail -n 1)
images=()
for f in "$packageDir"/*.AppImage; do
    [ -e "$f" ] && images+=("$f")
done
if [ ${#images[@]} -ne 1 ]; then
    echo "expected one AppImage in $packageDir, found ${#images[@]}" >&2
    exit 1
fi

# --appimage-extract writes squashfs-root/ in the current folder and needs no FUSE.
mkdir -p "$WORK/out"
rm -rf "$WORK/out/appdir" "$WORK/out/squashfs-root"
chmod +x "${images[0]}"
(cd "$WORK/out" && "${images[0]}" --appimage-extract >/dev/null)
mv "$WORK/out/squashfs-root" "$WORK/out/appdir"
echo "extracted ${images[0]} to $WORK/out/appdir"

# EditSyn's licence and every bundled package's (licences.py fails on an unmapped one).
"$PYTHON" "$SRC/packaging/release/licences.py" "$WORK/linux-64-gcc" "$WORK/out/licences"
