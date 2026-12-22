/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include <QString>

/** @brief The sound the Speech Editor puts under bleeped words: a built-in 1 kHz tone or a chosen sound file, as a bin clip */
class BleepSource
{
public:
    /** @brief An MLT playlist at least 60 seconds long: a 1 kHz tone when @p soundFile is empty, otherwise @p soundFile
     *  (@p soundSeconds long) repeated back to back */
    static QString mltXml(const QString &soundFile, double soundSeconds, double fps);
    /** @brief The bin id of the bleep clip for @p soundFile (empty: built-in tone), created in a "Bleeps" folder when needed.
     *  Returns an empty string when the sound cannot be loaded. */
    static QString binClipFor(const QString &soundFile);
};
