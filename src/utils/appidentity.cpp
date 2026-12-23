/*
    SPDX-FileCopyrightText: 2026 EditSyn authors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "appidentity.h"
#include "config-kdenlive.h"

#include <KLocalizedString>

QString AppIdentity::version()
{
    return QStringLiteral(EDITSYN_VERSION);
}

QString AppIdentity::title()
{
    return QStringLiteral("EditSyn %1").arg(version());
}

QString AppIdentity::basedOn()
{
    return i18n("based on Kdenlive %1", QStringLiteral(KDENLIVE_VERSION));
}

QString AppIdentity::appId()
{
    return QStringLiteral("io.github.smitht06.EditSyn");
}

KAboutData AppIdentity::aboutData()
{
    // The component name stays "kdenlive": it names the settings file (kdenliverc) and the data folders.
    KAboutData about(QStringLiteral("kdenlive"), QStringLiteral("EditSyn"), version(),
                     i18n("An open source video editor based on Kdenlive %1.", QStringLiteral(KDENLIVE_VERSION)), KAboutLicense::GPL_V3,
                     i18n("Copyright © 2007–2025 Kdenlive authors"), QString(), QStringLiteral("https://github.com/smitht06/red-kdenlive"));
    about.setDesktopFileName(appId());
    about.setOrganizationDomain(QByteArray("kde.org"));
    return about;
}
