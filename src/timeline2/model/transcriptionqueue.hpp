/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include <QMap>
#include <QPair>
#include <QString>
#include <QVector>
#include <optional>

class TextSession;
class TimelineItemModel;

/** @brief The source ranges still to transcribe for the Speech Editor, one clip after another in timeline order */
class TranscriptionQueue
{
public:
    struct Item
    {
        /** @brief Group tag of the clip session the words belong to */
        QString tag;
        /** @brief Bin clip whose source is transcribed */
        QString binId;
        /** @brief Source frames, both ends included */
        QPair<int, int> range;
    };
    /** @brief Appends the never-transcribed ranges of @p session's transcribable clips that are not queued yet. A session on
     *  another timeline replaces the queue. */
    void rebuild(TextSession *session);
    bool isEmpty() const;
    int size() const;
    /** @brief The item being transcribed, the first one */
    std::optional<Item> current() const;
    /** @brief The current item is done */
    void finished();
    /** @brief Drops every item */
    void stop();
    /** @brief "Transcribing clip 1 of 3…", with the part while the clip has several runs */
    QString progressText() const;
    /** @brief Pieces of one file closer than this are transcribed in one run, the gap included */
    static constexpr double bridgeSeconds = 30.;
    /** @brief The longest run, so progress shows and Stop loses little */
    static constexpr double longestRunSeconds = 600.;
    /** @brief @p ranges (source frames, ends included) as runs: joined across gaps shorter than @p bridge, none longer than @p longest */
    static QVector<QPair<int, int>> runs(QVector<QPair<int, int>> ranges, int bridge, int longest);

private:
    QVector<Item> m_items;
    const TimelineItemModel *m_timeline{nullptr};
    /** @brief Clips finished since the queue was last empty */
    QVector<QString> m_doneTags;
    /** @brief Runs finished per clip since the queue was last empty */
    QMap<QString, int> m_partsDone;
};
