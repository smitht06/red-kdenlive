/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "catch.hpp"
#include "tests_definitions.h"

#include "timeline2/model/bleepsource.hpp"

#include <QDomDocument>

TEST_CASE("TE-46 the built-in bleep is a 1 kHz tone", "[textedit]")
{
    QDomDocument doc;
    REQUIRE(doc.setContent(BleepSource::mltXml(QString(), 0., 25.)));
    bool found = false;
    const QDomNodeList producers = doc.elementsByTagName(QStringLiteral("producer"));
    for (int i = 0; i < producers.count(); ++i) {
        QString service;
        QString frequency;
        const QDomNodeList props = producers.at(i).toElement().elementsByTagName(QStringLiteral("property"));
        for (int j = 0; j < props.count(); ++j) {
            const QDomElement p = props.at(j).toElement();
            if (p.attribute(QStringLiteral("name")) == QLatin1String("mlt_service")) {
                service = p.text();
            } else if (p.attribute(QStringLiteral("name")) == QLatin1String("frequency")) {
                frequency = p.text();
            }
        }
        if (service == QLatin1String("tone")) {
            found = true;
            REQUIRE(frequency == QStringLiteral("1000"));
        }
    }
    REQUIRE(found);
}

TEST_CASE("TE-48 a short sound repeats to fill the bleep", "[textedit]")
{
    const QString file = sourcesPath + QStringLiteral("/small.mkv");
    QDomDocument doc;
    REQUIRE(doc.setContent(BleepSource::mltXml(file, 0.2, 25.)));
    const QDomNodeList entries = doc.elementsByTagName(QStringLiteral("entry"));
    REQUIRE(entries.count() >= 300);
    // Each repeat plays the whole 0.2 s sound
    REQUIRE(entries.at(0).toElement().attribute(QStringLiteral("in")) == QStringLiteral("0"));
    REQUIRE(entries.at(0).toElement().attribute(QStringLiteral("out")) == QStringLiteral("4"));
    REQUIRE(doc.toString().contains(file));
}
