#!/usr/bin/env bash
# Build EditSyn.app on Apple Silicon the way KDE's CI builds Kdenlive: KDE Craft
# with KDE's prebuilt cache, driven by CraftMaster and KDE's craft-ci settings
# (gitlab-templates/blocks/macos-base.yml; the settings are in packaging/craft/CraftConfig.ini),
# building this checkout through the editsyn/editsyn blueprint.
#
#   packaging/ci/build-macos.sh SRC WORK
#
# SRC is the EditSyn checkout, WORK an empty scratch folder (about 8 GB).
# Leaves WORK/out/EditSyn.app with its licences in Contents/Resources/licences, signed
# ad hoc; packaging/release/mac_package.py signs, notarizes and packs it. Never point
# WORK at a Craft root you use.
set -euo pipefail

if [ $# -ne 2 ]; then
    echo "usage: $0 SRC WORK" >&2
    exit 2
fi
SRC=$(cd "$1" && pwd -P)
mkdir -p "$2"
WORK=$(cd "$2" && pwd -P)
PYTHON=${PYTHON:-python3}

# KDE's tip on 2026-12-23. Move it after a local or CI build passes; build-linux.sh pins
# the same. KDE's craft-ci settings are in packaging/craft/CraftConfig.ini.
CRAFTMASTER_URL=https://github.com/KDE/craftmaster.git
CRAFTMASTER_REV=8a19d8fcab223b8b27126d98a46ed824b5948665

export LANG=en_US.UTF-8

# KDE's servers (invent.kde.org) refuse GitHub's runners: every clone of KDE's packaging
# repositories, by this script, CraftMaster or Craft (Craft, its blueprints), comes from KDE's
# GitHub mirror instead. Set in the environment, so no git config file changes.
export GIT_CONFIG_COUNT=1
export GIT_CONFIG_KEY_0=url.https://github.com/KDE/.insteadOf
export GIT_CONFIG_VALUE_0=https://invent.kde.org/packaging/

clone_pinned() { # URL DIR REV
    if [ ! -d "$2/.git" ]; then
        git clone --quiet "$1" "$2"
    fi
    git -C "$2" fetch --quiet origin
    git -C "$2" checkout --quiet --detach "$3"
}
clone_pinned "$CRAFTMASTER_URL" "$WORK/craftmaster" "$CRAFTMASTER_REV"

# CraftMaster puts the Craft root in WORK/macos-arm-clang (Root defaults to the
# folder that holds craftmaster/). --targets: KDE writes --target, which only
# works through argparse's prefix matching.
craftmaster() {
    "$PYTHON" "$WORK/craftmaster/CraftMaster.py" \
        --config "$SRC/packaging/craft/CraftConfig.ini" \
        --config-override "$SRC/packaging/craft/editsyn.ini" \
        --variables "EditSynSrc=$SRC" \
        --targets macos-arm-clang "$@"
}

# Set up craft settings and blueprint settings
craftmaster --setup
# Get Craft itself ready
craftmaster -c -i --options virtual.ignored=True --update craft
# Install all of our dependencies
craftmaster -c --install-deps editsyn
# Build the actual application
craftmaster -c --no-cache --options "editsyn.srcDir=$SRC" editsyn
# Package it up!
craftmaster -c --package --options "editsyn.srcDir=$SRC" editsyn

packageDir=$(craftmaster -c -q --get "packageDestinationDir()" virtual/base | tail -n 1)
dmgs=()
for f in "$packageDir"/*.dmg; do
    [ -e "$f" ] && dmgs+=("$f")
done
if [ ${#dmgs[@]} -ne 1 ]; then
    echo "expected one disk image in $packageDir, found ${#dmgs[@]}" >&2
    exit 1
fi

# Take EditSyn.app out of Craft's disk image; mac_package.py builds the real one.
mnt=$(mktemp -d "$WORK/dmg.XXXXXX")
detach() { hdiutil detach -quiet "$mnt" || hdiutil detach -quiet -force "$mnt" || true; }
hdiutil attach -readonly -nobrowse -noautoopen -mountpoint "$mnt" "${dmgs[0]}" >/dev/null
trap detach EXIT
mkdir -p "$WORK/out"
rm -rf "$WORK/out/EditSyn.app"
ditto "$mnt/EditSyn.app" "$WORK/out/EditSyn.app"
detach
trap - EXIT
rmdir "$mnt"

# EditSyn's licence and every bundled package's (licences.py fails on an unmapped one).
# Adding them breaks Craft's seal, so sign ad hoc again; release builds re-sign anyway.
"$PYTHON" "$SRC/packaging/release/licences.py" "$WORK/macos-arm-clang" "$WORK/out/licences"
rm -rf "$WORK/out/EditSyn.app/Contents/Resources/licences"
ditto "$WORK/out/licences" "$WORK/out/EditSyn.app/Contents/Resources/licences"
"$PYTHON" "$SRC/packaging/release/mac_package.py" adhoc "$WORK/out/EditSyn.app"
echo "built $WORK/out/EditSyn.app from ${dmgs[0]}"
