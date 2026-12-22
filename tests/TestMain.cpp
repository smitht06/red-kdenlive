/*
    SPDX-FileCopyrightText: 2018-2022 Jean-Baptiste Mardelle <jb@kdenlive.org>
    SPDX-FileCopyrightText: 2017-2019 Nicolas Carion <french.ebook.lover@gmail.com>
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
#define CATCH_CONFIG_RUNNER
#include "catch.hpp"

#include <QApplication>
#include <QFile>
#include <QString>
#include <QtEnvironmentVariables>

#include "bin/projectitemmodel.h"
#include "core.h"
#include "mltconnection.h"
#include "src/effects/effectsrepository.hpp"
#include <mlt++/MltFactory.h>
#include <mlt++/MltRepository.h>

/* This file is intended to remain empty.
Write your tests in a file with a name corresponding to what you're testing */

QString getMltRepositoryPath()
{
    for (auto varname : {"CRAFT_ROOT", "KDEROOT"}) {
        if (!qEnvironmentVariableIsSet(varname)) {
            continue;
        }

        qDebug() << varname << "envvar is set, try to use it for MLT repository path";
        // lib/mlt and lib/mlt-7 on Linux and Windows, plugins/mlt in Craft's macOS layout
        for (auto subdir : {"lib/mlt", "lib/mlt-7", "plugins/mlt"}) {
            const QString repositoryPath = QDir::cleanPath(qgetenv(varname) + QDir::separator() + QLatin1String(subdir));
            if (QFile::exists(repositoryPath)) {
                qDebug() << "Using this path as MLT repository path:" << repositoryPath;
                return repositoryPath;
            }
            qDebug() << repositoryPath << "does not exist ($" << varname << "/" << subdir << ")";
        }
        return {};
    }
    return {};
}

int main(int argc, char *argv[])
{
    QHashSeed::setDeterministicGlobalSeed();
    qputenv("MLT_REPOSITORY_DENY", "libmltqt:libmltglaxnimate");
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("kdenlive"));
    qSetMessagePattern(QStringLiteral("%{time hh:mm:ss.zzz } %{file}:%{line} -- %{message}"));

    QString repoPath = getMltRepositoryPath();
    if (!repoPath.isEmpty() && !qEnvironmentVariableIsSet("MLT_DATA")) {
        QString dataPath = QDir::cleanPath(repoPath + QStringLiteral("/../../share/mlt"));
        if (QFile::exists(dataPath)) {
            qDebug() << "Setting MLT_DATA to" << dataPath;
            qputenv("MLT_DATA", dataPath.toUtf8());
        }
    }

    std::unique_ptr<Mlt::Repository> repo(Mlt::Factory::init(repoPath.isEmpty() ? NULL : repoPath.toUtf8().constData()));
    qputenv("MLT_TESTS", QByteArray("1"));
    Core::build(LinuxPackageType::Unknown, true);
    MltConnection::construct(QString());
    // Create and decode a video to init MLT cache
    // Related to MLT issue https://github.com/mltframework/mlt/issues/1317
    QString path = QFileInfo("../tests/dataset/blue.mp4").absoluteFilePath();
    Mlt::Producer prod(pCore->getProjectProfile(), NULL, path.toUtf8().constData());
    Mlt::Frame *fr = prod.get_frame();
    delete fr;

    pCore->projectItemModel()->buildPlaylist(QUuid());
    // if Kdenlive is not installed, ensure we have one keyframable effect
    EffectsRepository::get()->reloadCustom(QFileInfo("../data/effects/audiobalance.xml").absoluteFilePath());

    int result = Catch::Session().run(argc, argv);
    pCore->cleanup();
    pCore->mediaUnavailable.reset();

    // global clean-up...
    // delete repo;
    pCore->projectItemModel()->clean();
    pCore->cleanup();
    return (result < 0xff ? result : 0xff);
}
