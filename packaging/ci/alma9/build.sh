#!/bin/bash
# SPDX-FileCopyrightText: 2025 Ben Cooksley <bcooksley@kde.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Copied from invent.kde.org/sysadmin/ci-images, craft-appimage-alma9/build.sh at commit
# d7cbd5d0ad73 (2026-08-05). One change: no GitLab runner, which only KDE's own CI uses.
set -e

# Enable the CodeReady Builder (CRB) repo (needed at least for some xcb-util-*-devel)
dnf install -y 'dnf-command(config-manager)'
dnf config-manager --set-enabled crb

# Update the system
dnf update -y

# Add some useful base packages
packages=(
    # install some core tools
    git-core
    git-lfs
    cmake
    # gcc-toolset includes fortran as needed by r-base
    gcc-toolset-14
    # python
    python3.11-devel
    python3.11-pip
    sqlite
    zlib
    # to run Appimages fuse is required. Craft runs eg. linuxdeploy as an Appimage
    fuse
    # qt
    at-spi2-atk-devel # accessibility
    mesa-vulkan-drivers vulkan-headers wayland-devel mesa-libGL-devel
    libX11-devel libX11-xcb libxcb-devel libxkbcommon-x11-devel libxkbcommon-devel libXi-devel
    libXcomposite-devel libXcursor-devel libXrandr-devel libXtst-devel
    xcb-util-devel
    xcb-util-cursor xcb-util-cursor-devel
    xcb-util-keysyms xcb-util-keysyms-devel
    xcb-util-renderutil xcb-util-renderutil-devel
    xcb-util-wm xcb-util-wm-devel
    xcb-util-image xcb-util-image-devel
    xorg-x11-util-macros
    flex bison gperf
    libicu-devel
    ruby
    patch
    file
    alsa-lib-devel
    nspr-devel nss-devel
    # QtWebEngine
    libxkbfile-devel libdrm-devel libXdamage-devel libxshmfence-devel gcc-toolset-14-libatomic-devel
    xorg-x11-proto-devel
    mesa-libgbm-devel
    # KDE Frameworks: Solid
    # We need libudev, it is part of systemd on AlmaLinux
    systemd-devel 
    # KDE Frameworks: KIO
    libmount-devel
    # KDE Frameworks: KWayland
    mesa-libEGL-devel
    # libquotient
    cargo
    # https://docs.appimage.org/packaging-guide/optional/appstream.html
    appstream-devel
)
dnf install -y "${packages[@]}"

# install powershell
if [ $(arch) == "x86_64" ]; then \
    pwshArch="x64"; \
else
    pwshArch="arm64"; \
fi
curl -L -o /tmp/powershell.tar.gz https://github.com/PowerShell/PowerShell/releases/download/v7.4.0/powershell-7.4.0-linux-$pwshArch.tar.gz
mkdir -p /opt/microsoft/powershell/7
tar zxf /tmp/powershell.tar.gz -C /opt/microsoft/powershell/7
rm /tmp/powershell.tar.gz
chmod +x /opt/microsoft/powershell/7/pwsh
ln -s /opt/microsoft/powershell/7/pwsh /usr/bin/pwsh

# install python modules needed for CI/CD tooling (upload, signing service,...)
python3.11 -m pip install --upgrade pip
python3.11 -m pip install pyyaml lxml paramiko requests

# let git work
git config --system merge.defaultToUpstream true

# Setup build and cache folders
mkdir /builds /cache
if [[ -d /home/user/ ]]; then
    chown user:user /builds /cache
fi
