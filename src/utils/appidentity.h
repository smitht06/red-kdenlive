/*
    SPDX-FileCopyrightText: 2026 EditSyn authors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include <KAboutData>
#include <QString>

/** @brief What EditSyn calls itself: its own version and app id, and the Kdenlive it is based on.
 *  Settings and data stay under the kdenlive component name, so a user's existing settings keep working. */
namespace AppIdentity {
/** @brief EditSyn's own version, e.g. "0.1.0" (EDITSYN_VERSION, set by the release commands) */
QString version();
/** @brief "EditSyn 0.1.0" */
QString title();
/** @brief "based on Kdenlive 27.03.70" (translated) */
QString basedOn();
/** @brief The macOS bundle identifier and Linux desktop entry id: "io.github.smitht06.EditSyn" */
QString appId();
/** @brief The application's about data: component "kdenlive", display name "EditSyn", EditSyn's version */
KAboutData aboutData();
} // namespace AppIdentity
