/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "mltpaths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

std::pair<QString, QString> MltPaths::macFallback(const QString &applicationDirPath)
{
    const QDir appDir(applicationDirPath);
    if (QFile::exists(appDir.absoluteFilePath(QStringLiteral("../PlugIns/mlt")))) {
        return {};
    }
    // <prefix>/bin/kdenlive.app/Contents/MacOS, or a plain <prefix>/bin
    const QStringList prefixes{QDir::cleanPath(appDir.absoluteFilePath(QStringLiteral("../../../.."))),
                               QDir::cleanPath(appDir.absoluteFilePath(QStringLiteral("..")))};
    auto firstExisting = [](const QString &prefix, const QStringList &subdirs) {
        for (const QString &subdir : subdirs) {
            const QString path = QDir::cleanPath(prefix + QLatin1Char('/') + subdir);
            if (QFileInfo(path).isDir()) {
                return path;
            }
        }
        return QString();
    };
    for (const QString &prefix : prefixes) {
        const QString plugins = firstExisting(prefix, {QStringLiteral("plugins/mlt"), QStringLiteral("lib/mlt-7"), QStringLiteral("lib/mlt")});
        if (!plugins.isEmpty()) {
            return {plugins, firstExisting(prefix, {QStringLiteral("share/mlt-7"), QStringLiteral("share/mlt")})};
        }
    }
    return {};
}
