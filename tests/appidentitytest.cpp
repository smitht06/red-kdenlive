/*
    SPDX-FileCopyrightText: 2026 EditSyn authors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
#include "catch.hpp"
#include "tests_definitions.h"

#include "config-kdenlive.h"
#include "utils/appidentity.h"

#include <KAboutData>
#include <KSharedConfig>
#include <QFile>
#include <QStandardPaths>

namespace {
// The splash QML as shipped: from the QML module's resources when they hold the source, else from the source tree.
QString splashSource(const QString &fileName)
{
    const QStringList paths{QStringLiteral(":/qt/qml/org/kde/kdenlive/") + fileName, sourcesPath + QStringLiteral("/../src/dialogs/") + fileName};
    for (const QString &path : paths) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            return QString::fromUtf8(file.readAll());
        }
    }
    return {};
}
} // namespace

TEST_CASE("RP-28 version shown", "[AppIdentity]")
{
    CHECK(AppIdentity::version() == QStringLiteral(EDITSYN_VERSION));
    CHECK(AppIdentity::title() == QStringLiteral("EditSyn " EDITSYN_VERSION));
    CHECK(AppIdentity::basedOn() == QStringLiteral("based on Kdenlive " KDENLIVE_VERSION));

    const KAboutData about = AppIdentity::aboutData();
    CHECK(about.version() == AppIdentity::version());
    CHECK(about.shortDescription().contains(AppIdentity::basedOn()));

    for (const QString &qml : {QStringLiteral("Splash.qml"), QStringLiteral("Simplesplash.qml")}) {
        const QString source = splashSource(qml);
        INFO(qml.toStdString());
        REQUIRE_FALSE(source.isEmpty());
        CHECK(source.contains(QStringLiteral("splash.editsynTitle")));
        CHECK(source.contains(QStringLiteral("splash.basedOn")));
    }
}

TEST_CASE("RP-30 credit line", "[AppIdentity]")
{
    for (const QString &qml : {QStringLiteral("Splash.qml"), QStringLiteral("Simplesplash.qml")}) {
        const QString source = splashSource(qml);
        INFO(qml.toStdString());
        REQUIRE_FALSE(source.isEmpty());
        CHECK_FALSE(source.contains(QStringLiteral("Made by KDE")));
        CHECK(source.contains(QStringLiteral("\"Based on Kdenlive\"")));
    }
}

TEST_CASE("RP-31 existing settings kept", "[AppIdentity]")
{
    QStandardPaths::setTestModeEnabled(true);
    const KAboutData about = AppIdentity::aboutData();
    CHECK(about.componentName() == QStringLiteral("kdenlive"));
    CHECK(about.desktopFileName() == AppIdentity::appId());
    CHECK(AppIdentity::appId() == QStringLiteral("io.github.smitht06.EditSyn"));

    KAboutData::setApplicationData(about);
    CHECK(KSharedConfig::openConfig()->name() == QStringLiteral("kdenliverc"));
    CHECK(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation).endsWith(QStringLiteral("/kdenlive")));
}
