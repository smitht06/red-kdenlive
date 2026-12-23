/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "sequencetextsession.hpp"
#include "bin/model/markerlistmodel.hpp"
#include "bin/projectclip.h"
#include "clipmodel.hpp"
#include "core.h"
#include "silenceremover.hpp"
#include "texteditsession.hpp"
#include "timelinefunctions.hpp"
#include "timelineitemmodel.hpp"
#include "trackmodel.hpp"

#include <KActionCategory>
#include <KActionCollection>
#include <KLocalizedString>
#include <QAction>
#include <QPoint>
#include <QSet>
#include <QUuid>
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
        // The cut is bounded by the remaining words that do not overlap the run: overlapping words of other tracks go with it
        const int runStart = words.at(i).start;
        int runEnd = runStart;
        for (int k = i; k <= j; ++k) {
            runEnd = std::max(runEnd, words.at(k).end);
        }
        for (int k = 0; k < words.size(); ++k) {
            if (deleted.at(k)) {
                continue;
            }
            if (words.at(k).end <= runStart) {
                from = std::max(from, words.at(k).end + margin);
            } else if (words.at(k).start >= runEnd) {
                to = std::min(to, words.at(k).start - margin);
            }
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
        plan.lockedTrack = lockedTrackFrom(plan.spans.first().first);
    }
    return plan;
}

QAction *SequenceTextSession::createAction(KActionCollection *collection, KActionCategory *category)
{
    auto *action = new QAction(QIcon::fromTheme(QStringLiteral("format-text-code")), i18n("Edit Sequence by Text…"), collection->parent());
    action->setToolTip(i18n("Edit the whole sequence by deleting, muting or bleeping words of one transcript"));
    if (category) {
        category->addAction(QStringLiteral("edit_sequence_by_text"), action);
    } else {
        collection->addAction(QStringLiteral("edit_sequence_by_text"), action);
    }
    return action;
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
            joinPieces(clips);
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

void SequenceTextSession::joinPieces(QVector<int> clips)
{
    // One track's clips in play order: an untagged piece that continues the recording of the clip before it joins that clip
    std::sort(clips.begin(), clips.end(), [this](int a, int b) { return m_timeline->getClipPosition(a) < m_timeline->getClipPosition(b); });
    const auto tagOf = [this](int clipId) { return QString::fromUtf8(m_timeline->getClipPtr(clipId)->service()->get(TextEditSession::groupProperty)); };
    const auto setTag = [this](int clipId, const QString &tag) {
        for (int id : {clipId, m_timeline->getClipSplitPartner(clipId)}) {
            if (id > -1) {
                m_timeline->getClipPtr(id)->service()->set(TextEditSession::groupProperty, tag.toUtf8().constData());
            }
        }
    };
    for (int i = 1; i < clips.size(); ++i) {
        const int previous = clips.at(i - 1);
        const int clip = clips.at(i);
        if (!tagOf(clip).isEmpty() || m_timeline->getClipBinId(clip) != m_timeline->getClipBinId(previous) || m_timeline->getClipPtr(clip)->getSpeed() <= 0. ||
            m_timeline->getClipPtr(previous)->getSpeed() <= 0. ||
            SilenceRemover::sourceRange(m_timeline, clip).first <= SilenceRemover::sourceRange(m_timeline, previous).second) {
            continue;
        }
        QString tag = tagOf(previous);
        if (tag.isEmpty()) {
            tag = QUuid::createUuid().toString(QUuid::WithoutBraces);
            setTag(previous, tag);
        }
        setTag(clip, tag);
    }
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
    // Touching pieces read as one stretch
    QVector<QPair<int, int>> joined;
    for (const auto &span : std::as_const(spans)) {
        if (!joined.isEmpty() && span.first <= joined.last().second) {
            joined.last().second = std::max(joined.last().second, span.second);
        } else {
            joined << span;
        }
    }
    return joined;
}

QVector<ClipDivider> SequenceTextSession::dividers() const
{
    const auto divider = [this](int session, int frame) {
        ClipDivider d;
        d.frame = frame;
        const auto clip = m_clips.at(session)->binClip();
        d.name = clip ? clip->clipName() : QString();
        d.binId = clip ? clip->clipId() : QString();
        d.transcribable = clip && isTranscribable(clip->clipType(), clip->hasAudio());
        return d;
    };
    QVector<ClipDivider> runs;
    QSet<int> withWords;
    int previous = -1;
    const auto words = visibleWords();
    for (int i = 0; i < words.size(); ++i) {
        const auto &w = words.at(i);
        withWords.insert(w.session);
        if (w.session != previous) {
            ClipDivider d = divider(w.session, m_timeline->getClipPosition(w.audioClipId));
            d.firstWord = i;
            runs << d;
            previous = w.session;
        }
    }
    QVector<ClipDivider> wordless;
    for (int i = 0; i < int(m_clips.size()); ++i) {
        if (withWords.contains(i)) {
            continue;
        }
        for (int piece : m_clips.at(i)->audioPieces()) {
            if (isSpeechTrack(m_timeline->getClipTrackId(piece))) {
                wordless << divider(i, m_timeline->getClipPosition(piece));
                break;
            }
        }
    }
    std::stable_sort(wordless.begin(), wordless.end(), [](const ClipDivider &a, const ClipDivider &b) { return a.frame < b.frame; });
    // Runs keep the transcript's order; clips without words go where they play
    QVector<ClipDivider> result;
    int next = 0;
    for (const auto &run : std::as_const(runs)) {
        while (next < wordless.size() && wordless.at(next).frame <= words.at(run.firstWord).start) {
            result << wordless.at(next++);
        }
        result << run;
    }
    while (next < wordless.size()) {
        result << wordless.at(next++);
    }
    // A name line only where the file changes
    QVector<ClipDivider> named;
    for (const auto &d : std::as_const(result)) {
        if (named.isEmpty() || d.binId.isEmpty() || named.last().binId != d.binId) {
            named << d;
        }
    }
    return named;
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

bool SequenceTextSession::cutInto(const QVector<QPair<int, int>> &spans, EditLog &log)
{
    QVector<int> tracks;
    for (int tid : m_timeline->getAllTracksIds()) {
        if (!m_timeline->isSubtitleTrack(tid)) {
            tracks << tid;
        }
    }
    const double fps = pCore->getCurrentFps();
    auto sorted = spans;
    std::sort(sorted.begin(), sorted.end());
    // Latest first, so the earlier spans keep their positions
    for (int i = sorted.size() - 1; i >= 0; --i) {
        const int from = sorted.at(i).first;
        const int to = sorted.at(i).second;
        const int length = to - from;
        if (length <= 0) {
            continue;
        }
        bool ok = log.record([&](Fun &undo, Fun &redo) {
            if (!TimelineFunctions::extractZoneWithUndo(m_timeline, tracks, QPoint(from, to), true, -1, {}, undo, redo, false)) {
                return false;
            }
            // Closing the gap with nothing after it would report "No clip selected"
            const bool follows =
                std::any_of(tracks.cbegin(), tracks.cend(), [&](int tid) { return !m_timeline->getItemsInRange(tid, to - 1, -1, true).empty(); });
            return !follows || TimelineFunctions::removeSpace(m_timeline, QPoint(from, to), undo, redo, tracks, false);
        });
        if (ok) {
            ok = log.record([&](Fun &undo, Fun &redo) { return cutGuides(from, to, fps, undo, redo); });
        }
        if (ok && m_timeline->hasSubtitleModel()) {
            ok = log.record([&](Fun &undo, Fun &redo) { return cutSubtitles(from, to, undo, redo); });
        }
        if (!ok) {
            log.undo()();
            return false;
        }
    }
    return true;
}

bool SequenceTextSession::cutGuides(int from, int to, double fps, Fun &undo, Fun &redo)
{
    auto guides = m_timeline->getGuideModel();
    for (const auto &guide : guides->getMarkersInRange(from, to - 1)) {
        if (!guides->removeMarker(guide.time(), undo, redo)) {
            return false;
        }
    }
    const QList<CommentedTime> later = guides->getMarkersInRange(to, -1);
    return later.isEmpty() || guides->moveMarkers(later, GenTime(to, fps), GenTime(from, fps), undo, redo);
}

bool SequenceTextSession::cutSubtitles(int from, int to, Fun &undo, Fun &redo)
{
    const int length = to - from;
    QVector<QPair<int, int>> later;
    for (int id : m_timeline->getAllSubIds()) {
        const int start = m_timeline->getItemPosition(id);
        const int end = start + m_timeline->getItemPlaytime(id);
        bool ok = true;
        if (start >= to) {
            later << qMakePair(start, id);
        } else if (end <= from) {
            continue;
        } else if (start >= from && end <= to) {
            ok = m_timeline->requestSubtitleDeletion(id, undo, redo, true, true);
        } else if (start < from && end > to) {
            ok = m_timeline->requestItemResize(id, end - start - length, true, false, undo, redo);
        } else if (start < from) {
            ok = m_timeline->requestItemResize(id, from - start, true, false, undo, redo);
        } else {
            // Starts inside the cut, ends after it: keep the part after the cut, at the cut's start
            ok = m_timeline->requestItemResize(id, end - to, false, false, undo, redo);
            if (ok) {
                later << qMakePair(to, id);
            }
        }
        if (!ok) {
            return false;
        }
    }
    std::sort(later.begin(), later.end());
    for (const auto &item : std::as_const(later)) {
        const int id = item.second;
        if (!m_timeline->requestSubtitleMove(id, m_timeline->getSubtitleLayer(id), item.first - length, true, true, true, true, undo, redo)) {
            return false;
        }
    }
    return true;
}

TextEditResult SequenceTextSession::deleteWords(const QVector<int> &visibleIndexes, int margin, const QString &undoText, QString &message)
{
    const SequenceCutPlan plan = planDelete(visibleIndexes, margin);
    if (plan.lockedTrack > -1) {
        message = i18n("Track %1 is locked.", m_timeline->getTrackFullName(plan.lockedTrack));
        return TextEditResult::Refused;
    }
    const QString mixMessage = i18n("Words inside a mix cannot be deleted.");
    if (plan.spans.isEmpty()) {
        if (!plan.skippedInMix.isEmpty()) {
            message = mixMessage;
            return TextEditResult::SkippedMix;
        }
        return TextEditResult::Nothing;
    }
    EditLog log;
    if (!cutInto(plan.spans, log)) {
        message = i18n("The sequence could not be cut.");
        return TextEditResult::Refused;
    }
    pCore->pushUndo(log.undo(), log.redo(), undoText);
    sync();
    if (!plan.skippedInMix.isEmpty()) {
        message = mixMessage;
        return TextEditResult::SkippedMix;
    }
    return TextEditResult::Done;
}

TextEditResult SequenceTextSession::removeFillers(int margin, QString &message)
{
    const auto words = visibleWords();
    QVector<int> fillers;
    for (int i = 0; i < words.size(); ++i) {
        if (Transcript::isFiller(wordOf(words.at(i)).text)) {
            fillers << i;
        }
    }
    return deleteWords(fillers, margin, i18n("Remove filler words"), message);
}

TextEditResult SequenceTextSession::deleteMatches(const QString &query, int margin, QString &message)
{
    return deleteWords(matches(query), margin, i18n("Delete all matches"), message);
}

int SequenceTextSession::lockedTrackFrom(int start) const
{
    for (int tid : m_timeline->getAllTracksIds()) {
        if (m_timeline->getTrackById_const(tid)->isLocked() && !m_timeline->getItemsInRange(tid, start, -1, true).empty()) {
            return tid;
        }
    }
    return -1;
}

TextEditResult SequenceTextSession::removeNoSpeech(int margin, QString &message)
{
    // Where the speech tracks play, minus where any of their clips has speech
    QVector<QPair<int, int>> covered;
    QVector<QPair<int, int>> speech;
    for (const auto &session : m_clips) {
        QVector<QPair<int, int>> pieces;
        for (int piece : session->audioPieces()) {
            if (isSpeechTrack(m_timeline->getClipTrackId(piece))) {
                const int start = m_timeline->getClipPosition(piece);
                pieces << qMakePair(start, start + m_timeline->getClipPlaytime(piece));
            }
        }
        if (pieces.isEmpty()) {
            continue;
        }
        covered << pieces;
        if (session->visibleWords().isEmpty()) {
            // Nothing transcribed or nothing said: never cut it as silence
            speech << pieces;
            continue;
        }
        const auto silent = session->noSpeechSpans(margin);
        for (const auto &piece : std::as_const(pieces)) {
            int cursor = piece.first;
            for (const auto &gap : silent) {
                const int from = std::max(gap.first, piece.first);
                const int to = std::min(gap.second, piece.second);
                if (to <= from) {
                    continue;
                }
                if (from > cursor) {
                    speech << qMakePair(cursor, from);
                }
                cursor = std::max(cursor, to);
            }
            if (cursor < piece.second) {
                speech << qMakePair(cursor, piece.second);
            }
        }
        // Untranscribed parts are not silence either
        speech << session->untranscribedSpans();
    }
    const auto merge = [](QVector<QPair<int, int>> spans) {
        std::sort(spans.begin(), spans.end());
        QVector<QPair<int, int>> merged;
        for (const auto &span : std::as_const(spans)) {
            if (!merged.isEmpty() && span.first <= merged.last().second) {
                merged.last().second = std::max(merged.last().second, span.second);
            } else if (span.second > span.first) {
                merged << span;
            }
        }
        return merged;
    };
    covered = merge(covered);
    speech = merge(speech);
    QVector<QPair<int, int>> cuts;
    for (const auto &span : std::as_const(covered)) {
        int cursor = span.first;
        for (const auto &talk : std::as_const(speech)) {
            if (talk.second <= cursor || talk.first >= span.second) {
                continue;
            }
            if (talk.first > cursor) {
                cuts << qMakePair(cursor, talk.first);
            }
            cursor = std::max(cursor, talk.second);
        }
        if (cursor < span.second) {
            cuts << qMakePair(cursor, span.second);
        }
    }
    const auto mixes = mixRegions();
    bool skipped = false;
    cuts.erase(std::remove_if(cuts.begin(), cuts.end(),
                              [&](const QPair<int, int> &c) {
                                  const bool inMix = std::any_of(mixes.cbegin(), mixes.cend(),
                                                                 [&c](const QPair<int, int> &m) { return c.first < m.second && c.second > m.first; });
                                  skipped = skipped || inMix;
                                  return inMix;
                              }),
               cuts.end());
    if (cuts.isEmpty()) {
        return TextEditResult::Nothing;
    }
    const int locked = lockedTrackFrom(cuts.first().first);
    if (locked > -1) {
        message = i18n("Track %1 is locked.", m_timeline->getTrackFullName(locked));
        return TextEditResult::Refused;
    }
    EditLog log;
    if (!cutInto(cuts, log)) {
        message = i18n("The sequence could not be cut.");
        return TextEditResult::Refused;
    }
    pCore->pushUndo(log.undo(), log.redo(), i18n("Remove silence"));
    sync();
    if (skipped) {
        message = i18n("Silence inside a mix was kept.");
        return TextEditResult::SkippedMix;
    }
    return TextEditResult::Done;
}

QVector<QVector<int>> SequenceTextSession::localIndexes(const QVector<int> &visibleIndexes) const
{
    QVector<QVector<int>> local(int(m_clips.size()));
    const auto words = visibleWords();
    QVector<QVector<VisibleWord>> clipWords;
    for (const auto &session : m_clips) {
        clipWords << session->visibleWords();
    }
    for (int index : visibleIndexes) {
        if (index < 0 || index >= words.size()) {
            continue;
        }
        const VisibleWord &w = words.at(index);
        const auto &own = clipWords.at(w.session);
        for (int k = 0; k < own.size(); ++k) {
            if (own.at(k).word == w.word && own.at(k).start == w.start) {
                local[w.session] << k;
                break;
            }
        }
    }
    return local;
}

TextEditResult SequenceTextSession::silenceWords(const QVector<int> &visibleIndexes, bool bleep, QString &message)
{
    const auto local = localIndexes(visibleIndexes);
    EditLog log;
    bool skipped = false;
    for (int i = 0; i < local.size(); ++i) {
        if (local.at(i).isEmpty()) {
            continue;
        }
        QString clipMessage;
        const TextEditResult result =
            bleep ? m_clips.at(i)->bleepWordsInto(local.at(i), log, clipMessage) : m_clips.at(i)->muteWordsInto(local.at(i), log, clipMessage);
        if (result == TextEditResult::Refused) {
            log.undo()();
            message = clipMessage;
            return result;
        }
        if (result == TextEditResult::SkippedMix) {
            skipped = true;
            message = clipMessage;
        }
    }
    if (log.isEmpty()) {
        return skipped ? TextEditResult::SkippedMix : TextEditResult::Nothing;
    }
    pCore->pushUndo(log.undo(), log.redo(), bleep ? i18n("Bleep words") : i18n("Mute words"));
    return skipped ? TextEditResult::SkippedMix : TextEditResult::Done;
}

TextEditResult SequenceTextSession::muteWords(const QVector<int> &visibleIndexes, QString &message)
{
    return silenceWords(visibleIndexes, false, message);
}

TextEditResult SequenceTextSession::muteMatches(const QString &query, QString &message)
{
    return muteWords(matches(query), message);
}

TextEditResult SequenceTextSession::bleepWords(const QVector<int> &visibleIndexes, QString &message)
{
    return silenceWords(visibleIndexes, true, message);
}

TextEditResult SequenceTextSession::bleepMatches(const QString &query, QString &message)
{
    return bleepWords(matches(query), message);
}
