/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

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
    /** @brief "Transcribing clip 1 of 3…" */
    QString progressText() const;

private:
    QVector<Item> m_items;
    const TimelineItemModel *m_timeline{nullptr};
    /** @brief Clips finished since the queue was last empty */
    QVector<QString> m_doneTags;
};
