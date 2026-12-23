# SPDX-FileCopyrightText: KDE Sysadmin <sysadmin@kde.org>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# KDE's craft-appimage-alma9 image, from KDE's own recipe: invent.kde.org/sysadmin/ci-images,
# craft-appimage-alma9/ at commit d7cbd5d0ad73 (2026-08-05). KDE's registry refuses GitHub's
# runners, so the linux job builds it itself. AlmaLinux 9 has glibc 2.34, so the .deb runs
# on Ubuntu 22.04 and later. To follow KDE, copy their Dockerfile and build.sh again.
FROM almalinux:9.8

LABEL Description="EditSyn's copy of KDE's AlmaLinux 9.8 image for building AppImages with Craft"

COPY build.sh /var/lib/ci-files/

RUN /var/lib/ci-files/build.sh && \
    dnf clean all

RUN printf 'PKG_CONFIG_PATH=%s\nsource /opt/rh/gcc-toolset-14/enable\n' "$(/usr/bin/pkg-config --variable pc_path pkg-config)" >> /root/.bashrc

CMD ["/bin/bash","-l"]
