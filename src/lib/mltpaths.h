/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include <QString>
#include <utility>

namespace MltPaths {
/** @brief Where MLT's plugins and data are when a program runs outside a self-contained macOS bundle, such as a KDE Craft build.
 *  MLT on macOS only looks in <bundle>/Contents/PlugIns/mlt and ignores $MLT_REPOSITORY, so the plugin folder must be passed to
 *  Mlt::Factory::init(). When the bundle has no PlugIns/mlt, this searches the install prefix holding the bundle (or the executable)
 *  for plugins/mlt, lib/mlt-7, lib/mlt and share/mlt-7, share/mlt.
 *  @param applicationDirPath the folder of the running executable
 *  @returns {plugins folder, data folder}; an entry is empty when the bundle has its own MLT or nothing is found */
std::pair<QString, QString> macFallback(const QString &applicationDirPath);
} // namespace MltPaths
