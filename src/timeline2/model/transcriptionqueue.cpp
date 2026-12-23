/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "transcriptionqueue.hpp"
#include "bin/projectclip.h"
#include "core.h"
#include "sequencetextsession.hpp"
#include "texteditsession.hpp"
#include "timelineitemmodel.hpp"

#include <KLocalizedString>
#include <QSet>
#include <algorithm>
#include <cmath>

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
    // Each file's missing source, over every clip that uses it, in the order the files first play
    QStringList files;
    QMap<QString, QString> tagOf;
    QMap<QString, QVector<QPair<int, int>>> missing;
    for (TextEditSession *clip : session->clipSessions()) {
        const auto bin = clip->binClip();
        if (!bin || clip->groupTag().isEmpty() || !SequenceTextSession::isTranscribable(bin->clipType(), bin->hasAudio())) {
            continue;
        }
        const QString binId = bin->clipId();
        if (!tagOf.contains(binId)) {
            files << binId;
            tagOf.insert(binId, clip->groupTag());
        }
        missing[binId] << clip->sourceMissingRanges();
    }
    const double fps = pCore->getCurrentFps();
    for (const QString &binId : std::as_const(files)) {
        for (const auto &range : runs(missing.value(binId), int(std::lround(bridgeSeconds * fps)), int(std::lround(longestRunSeconds * fps)))) {
            // A run already queued (by an earlier rebuild) is not queued twice
            const bool queued = std::any_of(m_items.cbegin(), m_items.cend(), [&](const Item &item) {
                return item.binId == binId && item.range.first <= range.second && range.first <= item.range.second;
            });
            if (!queued) {
                m_items << Item{tagOf.value(binId), binId, range};
            }
        }
    }
}

QVector<QPair<int, int>> TranscriptionQueue::runs(QVector<QPair<int, int>> ranges, int bridge, int longest)
{
    std::sort(ranges.begin(), ranges.end());
    // Two clips may use the same source: one set of separate ranges first
    QVector<QPair<int, int>> separate;
    for (const auto &r : std::as_const(ranges)) {
        if (!separate.isEmpty() && r.first <= separate.last().second + 1) {
            separate.last().second = std::max(separate.last().second, r.second);
        } else {
            separate << r;
        }
    }
    QVector<QPair<int, int>> result;
    for (const auto &r : std::as_const(separate)) {
        for (int start = r.first; start <= r.second; start += longest) {
            const QPair<int, int> part{start, std::min(r.second, start + longest - 1)};
            const bool joins = !result.isEmpty() && part.first - result.last().second - 1 < bridge && part.second - result.last().first + 1 <= longest;
            if (joins) {
                result.last().second = part.second;
            } else {
                result << part;
            }
        }
    }
    return result;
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
    m_partsDone[tag] += 1;
    const bool more = std::any_of(m_items.cbegin(), m_items.cend(), [&tag](const Item &item) { return item.tag == tag; });
    if (!more && !m_doneTags.contains(tag)) {
        m_doneTags << tag;
    }
    if (m_items.isEmpty()) {
        m_doneTags.clear();
        m_partsDone.clear();
    }
}

void TranscriptionQueue::stop()
{
    m_items.clear();
    m_doneTags.clear();
    m_partsDone.clear();
}

QString TranscriptionQueue::progressText() const
{
    QSet<QString> pending;
    for (const auto &item : m_items) {
        pending.insert(item.tag);
    }
    const int total = int(m_doneTags.size() + pending.size());
    const QString tag = m_items.isEmpty() ? QString() : m_items.constFirst().tag;
    const int partsLeft = int(std::count_if(m_items.cbegin(), m_items.cend(), [&tag](const Item &item) { return item.tag == tag; }));
    const int parts = m_partsDone.value(tag) + partsLeft;
    if (parts > 1) {
        return i18n("Transcribing clip %1 of %2, part %3 of %4…", int(m_doneTags.size()) + 1, total, m_partsDone.value(tag) + 1, parts);
    }
    return i18n("Transcribing clip %1 of %2…", int(m_doneTags.size()) + 1, total);
}
