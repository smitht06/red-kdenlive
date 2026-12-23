/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "transcriptionqueue.hpp"
#include "bin/projectclip.h"
#include "sequencetextsession.hpp"
#include "texteditsession.hpp"
#include "timelineitemmodel.hpp"

#include <KLocalizedString>
#include <QSet>

void TranscriptionQueue::rebuild(TextSession *session)
{
    const TimelineItemModel *timeline = session ? session->timeline().get() : nullptr;
    if (timeline != m_timeline) {
        stop();
        m_timeline = timeline;
    }
    if (!session) {
        return;
    }
    for (TextEditSession *clip : session->clipSessions()) {
        const auto bin = clip->binClip();
        if (!bin || clip->groupTag().isEmpty() || !SequenceTextSession::isTranscribable(bin->clipType(), bin->hasAudio())) {
            continue;
        }
        const QString binId = bin->clipId();
        for (const auto &range : clip->sourceMissingRanges()) {
            // Another instance of the same bin clip may already have queued this part of the source
            const bool queued = std::any_of(m_items.cbegin(), m_items.cend(), [&](const Item &item) {
                return item.binId == binId && item.range.first <= range.second && range.first <= item.range.second;
            });
            if (!queued) {
                m_items << Item{clip->groupTag(), binId, range};
            }
        }
    }
}

bool TranscriptionQueue::isEmpty() const
{
    return m_items.isEmpty();
}

int TranscriptionQueue::size() const
{
    return int(m_items.size());
}

std::optional<TranscriptionQueue::Item> TranscriptionQueue::current() const
{
    if (m_items.isEmpty()) {
        return std::nullopt;
    }
    return m_items.constFirst();
}

void TranscriptionQueue::finished()
{
    if (m_items.isEmpty()) {
        return;
    }
    const QString tag = m_items.takeFirst().tag;
    const bool more = std::any_of(m_items.cbegin(), m_items.cend(), [&tag](const Item &item) { return item.tag == tag; });
    if (!more && !m_doneTags.contains(tag)) {
        m_doneTags << tag;
    }
    if (m_items.isEmpty()) {
        m_doneTags.clear();
    }
}

void TranscriptionQueue::stop()
{
    m_items.clear();
    m_doneTags.clear();
}

QString TranscriptionQueue::progressText() const
{
    QSet<QString> pending;
    for (const auto &item : m_items) {
        pending.insert(item.tag);
    }
    const int total = int(m_doneTags.size() + pending.size());
    return i18n("Transcribing clip %1 of %2…", int(m_doneTags.size()) + 1, total);
}
