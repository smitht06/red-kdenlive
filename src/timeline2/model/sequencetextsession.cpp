/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "sequencetextsession.hpp"
#include "bin/projectclip.h"
#include "clipmodel.hpp"
#include "texteditsession.hpp"
#include "timelineitemmodel.hpp"
#include "trackmodel.hpp"

#include <QSet>
#include <algorithm>

const char *SequenceTextSession::speechProperty = "kdenlive:textedit_speech";

SequenceTextSession::SequenceTextSession(std::shared_ptr<TimelineItemModel> timeline)
    : m_timeline(std::move(timeline))
{
    sync();
}

SequenceTextSession::~SequenceTextSession() = default;

bool SequenceTextSession::isTranscribable(ClipType::ProducerType type, bool hasAudio)
{
    return hasAudio && type != ClipType::Playlist && type != ClipType::Timeline;
}

QVector<QPair<int, int>> SequenceTextSession::mixRegions() const
{
    QVector<QPair<int, int>> regions;
    for (const auto &entry : m_timeline->m_allClips) {
        const int tid = m_timeline->getClipTrackId(entry.first);
        if (tid < 0) {
            continue;
        }
        const auto mixes = m_timeline->getTrackById_const(tid)->getMixInfo(entry.first);
        if (mixes.first.firstClipId > -1) {
            regions << qMakePair(mixes.first.secondClipInOut.first, mixes.first.firstClipInOut.second);
        }
    }
    return regions;
}

SequenceCutPlan SequenceTextSession::planDelete(const QVector<int> &visibleIndexes, int margin) const
{
    SequenceCutPlan plan;
    const auto words = visibleWords();
    const auto mixes = mixRegions();
    QVector<bool> deleted(words.size(), false);
    for (int index : visibleIndexes) {
        if (index >= 0 && index < words.size()) {
            deleted[index] = true;
        }
    }
    QVector<QPair<int, int>> cuts;
    for (int i = 0; i < words.size(); ++i) {
        if (!deleted.at(i)) {
            continue;
        }
        int j = i;
        while (j + 1 < words.size() && deleted.at(j + 1)) {
            ++j;
        }
        const int firstPiece = words.at(i).audioClipId;
        const int lastPiece = words.at(j).audioClipId;
        int from = m_timeline->getClipPosition(firstPiece);
        int to = m_timeline->getClipPosition(lastPiece) + m_timeline->getClipPlaytime(lastPiece);
        if (i > 0) {
            from = std::max(from, words.at(i - 1).end + margin);
        }
        if (j + 1 < words.size()) {
            to = std::min(to, words.at(j + 1).start - margin);
        }
        const bool inMix = std::any_of(mixes.cbegin(), mixes.cend(), [from, to](const QPair<int, int> &m) { return from < m.second && to > m.first; });
        if (inMix) {
            for (int k = i; k <= j; ++k) {
                plan.skippedInMix << k;
            }
        } else if (to > from) {
            cuts << qMakePair(from, to);
        }
        i = j;
    }
    std::sort(cuts.begin(), cuts.end());
    for (const auto &cut : std::as_const(cuts)) {
        if (!plan.spans.isEmpty() && cut.first <= plan.spans.last().second) {
            plan.spans.last().second = std::max(plan.spans.last().second, cut.second);
        } else {
            plan.spans << cut;
        }
    }
    if (!plan.spans.isEmpty()) {
        const int start = plan.spans.first().first;
        for (int tid : m_timeline->getAllTracksIds()) {
            if (m_timeline->getTrackById_const(tid)->isLocked() && !m_timeline->getItemsInRange(tid, start, -1, true).empty()) {
                plan.lockedTrack = tid;
                break;
            }
        }
    }
    return plan;
}

std::shared_ptr<TimelineItemModel> SequenceTextSession::timeline() const
{
    return m_timeline;
}

bool SequenceTextSession::isBleep(int clipId) const
{
    const char *value = m_timeline->getClipPtr(clipId)->service()->get(TextEditSession::bleepProperty);
    return value && *value;
}

QVector<int> SequenceTextSession::audioTracks() const
{
    QVector<int> tracks;
    for (int tid : m_timeline->getTracksIds(true)) {
        tracks << tid;
    }
    std::sort(tracks.begin(), tracks.end(), [this](int a, int b) { return m_timeline->getTrackPosition(a) > m_timeline->getTrackPosition(b); });
    return tracks;
}

bool SequenceTextSession::isSpeechTrack(int trackId) const
{
    return m_timeline->getTrackProperty(trackId, QString::fromUtf8(speechProperty)).toString() == QLatin1String("1");
}

void SequenceTextSession::setSpeechTrack(int trackId, bool on)
{
    m_timeline->getTrackById(trackId)->setProperty(QString::fromUtf8(speechProperty), on ? QStringLiteral("1") : QStringLiteral("0"));
    sync();
}

void SequenceTextSession::sync()
{
    QVector<int> clipsOnSpeech;
    for (int tid : audioTracks()) {
        bool hasClip = false;
        QVector<int> clips;
        for (const auto &entry : m_timeline->m_allClips) {
            if (m_timeline->getClipTrackId(entry.first) == tid && !isBleep(entry.first)) {
                hasClip = true;
                clips << entry.first;
            }
        }
        if (hasClip && m_timeline->getTrackProperty(tid, QString::fromUtf8(speechProperty)).toString().isEmpty()) {
            m_timeline->getTrackById(tid)->setProperty(QString::fromUtf8(speechProperty), QStringLiteral("1"));
        }
        if (isSpeechTrack(tid)) {
            clipsOnSpeech << clips;
        }
    }
    std::sort(clipsOnSpeech.begin(), clipsOnSpeech.end(), [this](int a, int b) {
        return m_timeline->getClipPosition(a) != m_timeline->getClipPosition(b) ? m_timeline->getClipPosition(a) < m_timeline->getClipPosition(b) : a < b;
    });
    // Keep the sessions whose clips are still there, so pointers to them stay valid
    std::vector<std::unique_ptr<TextEditSession>> kept;
    QSet<QString> seen;
    for (int clipId : std::as_const(clipsOnSpeech)) {
        const QString tag = QString::fromUtf8(m_timeline->getClipPtr(clipId)->service()->get(TextEditSession::groupProperty));
        if (!tag.isEmpty() && seen.contains(tag)) {
            continue;
        }
        std::unique_ptr<TextEditSession> session;
        if (!tag.isEmpty()) {
            for (auto &existing : m_clips) {
                if (existing && existing->groupTag() == tag) {
                    session = std::move(existing);
                    break;
                }
            }
        }
        if (!session) {
            session = std::make_unique<TextEditSession>(m_timeline, clipId);
        } else {
            session->reloadTranscript();
        }
        if (session->groupTag().isEmpty()) {
            continue;
        }
        seen.insert(session->groupTag());
        kept.push_back(std::move(session));
    }
    m_clips = std::move(kept);
}

TextEditSession *SequenceTextSession::clipSession(const QString &tag)
{
    for (auto &session : m_clips) {
        if (session->groupTag() == tag) {
            return session.get();
        }
    }
    return nullptr;
}

QVector<TextEditSession *> SequenceTextSession::clipSessions()
{
    QVector<TextEditSession *> sessions;
    for (auto &session : m_clips) {
        sessions << session.get();
    }
    return sessions;
}

QVector<VisibleWord> SequenceTextSession::visibleWords() const
{
    QVector<VisibleWord> words;
    for (int i = 0; i < int(m_clips.size()); ++i) {
        for (VisibleWord w : m_clips.at(i)->visibleWords()) {
            const int track = m_timeline->getClipTrackId(w.audioClipId);
            if (track < 0 || !isSpeechTrack(track)) {
                continue;
            }
            w.session = i;
            words << w;
        }
    }
    std::stable_sort(words.begin(), words.end(), [this](const VisibleWord &a, const VisibleWord &b) {
        if (a.start != b.start) {
            return a.start < b.start;
        }
        return m_timeline->getTrackPosition(m_timeline->getClipTrackId(a.audioClipId)) >
               m_timeline->getTrackPosition(m_timeline->getClipTrackId(b.audioClipId));
    });
    return words;
}

const TranscriptWord &SequenceTextSession::wordOf(const VisibleWord &word) const
{
    return m_clips.at(word.session)->wordOf(word);
}

QVector<QPair<int, int>> SequenceTextSession::untranscribedSpans() const
{
    QVector<QPair<int, int>> spans;
    for (const auto &session : m_clips) {
        spans << session->untranscribedSpans();
    }
    std::sort(spans.begin(), spans.end());
    return spans;
}

QVector<ClipDivider> SequenceTextSession::dividers() const
{
    const auto divider = [this](int session, int frame) {
        ClipDivider d;
        d.frame = frame;
        const auto clip = m_clips.at(session)->binClip();
        d.name = clip ? clip->clipName() : QString();
        d.transcribable = clip && isTranscribable(clip->clipType(), clip->hasAudio());
        return d;
    };
    QVector<ClipDivider> result;
    QSet<int> withWords;
    int previous = -1;
    for (const auto &w : visibleWords()) {
        withWords.insert(w.session);
        if (w.session != previous) {
            result << divider(w.session, m_timeline->getClipPosition(w.audioClipId));
            previous = w.session;
        }
    }
    for (int i = 0; i < int(m_clips.size()); ++i) {
        if (withWords.contains(i)) {
            continue;
        }
        for (int piece : m_clips.at(i)->audioPieces()) {
            if (isSpeechTrack(m_timeline->getClipTrackId(piece))) {
                result << divider(i, m_timeline->getClipPosition(piece));
                break;
            }
        }
    }
    std::stable_sort(result.begin(), result.end(), [](const ClipDivider &a, const ClipDivider &b) { return a.frame < b.frame; });
    return result;
}

QVector<int> SequenceTextSession::matches(const QString &query) const
{
    QStringList texts;
    for (const auto &w : visibleWords()) {
        texts << wordOf(w).text;
    }
    QVector<int> result;
    for (const auto &match : Transcript::findMatches(texts, query)) {
        result << match;
    }
    return result;
}

TextEditResult SequenceTextSession::deleteWords(const QVector<int> &, int, const QString &, QString &)
{
    return TextEditResult::Nothing;
}

TextEditResult SequenceTextSession::removeFillers(int, QString &)
{
    return TextEditResult::Nothing;
}

TextEditResult SequenceTextSession::deleteMatches(const QString &, int, QString &)
{
    return TextEditResult::Nothing;
}

TextEditResult SequenceTextSession::removeNoSpeech(int, QString &)
{
    return TextEditResult::Nothing;
}

TextEditResult SequenceTextSession::muteWords(const QVector<int> &, QString &)
{
    return TextEditResult::Nothing;
}

TextEditResult SequenceTextSession::muteMatches(const QString &, QString &)
{
    return TextEditResult::Nothing;
}

TextEditResult SequenceTextSession::bleepWords(const QVector<int> &, QString &)
{
    return TextEditResult::Nothing;
}

TextEditResult SequenceTextSession::bleepMatches(const QString &, QString &)
{
    return TextEditResult::Nothing;
}
