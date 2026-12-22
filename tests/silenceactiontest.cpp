/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "catch.hpp"
#include "tests_definitions.h"

#include "timeline2/model/silenceremover.hpp"

#include <KActionCategory>
#include <KActionCollection>
#include <KLocalizedString>

#include <QAction>
#include <QDomDocument>
#include <QFile>

TEST_CASE("SD-3 Detect Silence shortcut is configurable with no default", "[silence]")
{
    QObject owner;
    KActionCollection collection(&owner);
    KActionCategory category(i18n("Current Selection"), &collection);
    QAction *action = SilenceRemover::createAction(&collection, &category);
    REQUIRE(action);
    REQUIRE(collection.action(QStringLiteral("detect_silence")) == action);
    REQUIRE(action->text() == i18n("Detect Silence…"));
    REQUIRE(action->icon().name() == QStringLiteral("audio-volume-muted"));
    REQUIRE(action->shortcut().isEmpty());
    REQUIRE(collection.defaultShortcuts(action).isEmpty());
    REQUIRE(collection.isShortcutsConfigurable(action));
    REQUIRE(category.actions().contains(action));
}

TEST_CASE("SD-2 Detect Silence is in Sequence > Current Clip", "[silence]")
{
    QFile file(sourcesPath + QStringLiteral("/../src/kdenliveui.rc"));
    REQUIRE(file.open(QIODevice::ReadOnly));
    QDomDocument doc;
    REQUIRE(doc.setContent(&file));
    QDomElement currentClip;
    const QDomNodeList menus = doc.elementsByTagName(QStringLiteral("Menu"));
    for (int i = 0; i < menus.count(); ++i) {
        const QDomElement menu = menus.at(i).toElement();
        if (menu.attribute(QStringLiteral("name")) == QLatin1String("current_clip") &&
            menu.parentNode().toElement().attribute(QStringLiteral("name")) == QLatin1String("sequence")) {
            currentClip = menu;
        }
    }
    REQUIRE_FALSE(currentClip.isNull());
    QStringList names;
    for (QDomElement child = currentClip.firstChildElement(QStringLiteral("Action")); !child.isNull();
         child = child.nextSiblingElement(QStringLiteral("Action"))) {
        names << child.attribute(QStringLiteral("name"));
    }
    REQUIRE(names.contains(QStringLiteral("detect_silence")));
    REQUIRE(names.indexOf(QStringLiteral("detect_silence")) == names.indexOf(QStringLiteral("edit_item_speed")) + 1);
    // The menu layout changed, so the rc version must be bumped for existing user copies
    REQUIRE(doc.documentElement().attribute(QStringLiteral("version")).toInt() >= 255);
}
