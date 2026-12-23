/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "texteditsession.hpp"
#include "bin/projectclip.h"
#include "bin/projectitemmodel.h"
#include "bleepsource.hpp"
#include "core.h"
#include "editlog.hpp"
#include "kdenlivesettings.h"
#include "silenceremover.hpp"
#include "timelinefunctions.hpp"
#include "timelineitemmodel.hpp"
#include "trackmodel.hpp"

#include <KActionCategory>
#include <KActionCollection>
#include <KLocalizedString>
#include <QAction>
#include <QMap>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <climits>
#include <cmath>
#include <numeric>

const char *TextEditSession::groupProperty = "kdenlive:texteditgroup";
const char *TextEditSession::bleepProperty = "kdenlive:texteditbleep";

QString TextEditSession::tagOf(const std::shared_ptr<TimelineItemModel> &timeline, int clipId)
{
    if (clipId < 0 || !timeline->isClip(clipId)) {
        return QString();
    }
    return QString::fromUtf8(timeline->getClipPtr(clipId)->service()->get(TextEditSession::groupProperty));
}

TextEditSession::TextEditSession(std::shared_ptr<TimelineItemModel> timeline, int clipId)
    : m_timeline(std::move(timeline))
{
    const int audio = audioClipFor(m_timeline, clipId);
    if (audio < 0) {
        return;
    }
    const int partner = m_timeline->getClipSplitPartner(audio);
    m_tag = tagOf(m_timeline, audio);
    if (m_tag.isEmpty()) {
        m_tag = tagOf(m_timeline, partner);
    }
    if (m_tag.isEmpty()) {
        m_tag = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    for (int id : {audio, partner}) {
        if (id > -1) {
            m_timeline->getClipPtr(id)->service()->set(groupProperty, m_tag.toUtf8().constData());
        }
    }
    m_binId = m_timeline->getClipBinId(audio);
    reloadTranscript();
}

int TextEditSession::audioClipFor(const std::shared_ptr<TimelineItemModel> &timeline, int clipId)
{
    if (!timeline->isClip(clipId)) {
        return -1;
    }
    const int trackId = timeline->getClipTrackId(clipId);
    if (trackId > -1 && timeline->isAudioTrack(trackId)) {
        return clipId;
    }
    const int partner = timeline->getClipSplitPartner(clipId);
    if (partner > -1 && timeline->isAudioTrack(timeline->getClipTrackId(partner))) {
        return partner;
    }
    return -1;
}

QString TextEditSession::groupTag() const
{
    return m_tag;
}

Transcript &TextEditSession::transcript()
{
    return m_transcript;
}

void TextEditSession::reloadTranscript()
{
    const auto clip = binClip();
    const QString text = clip ? clip->getProducerProperty(Transcript::property) : QString();
    if (text == m_transcriptText && !m_transcriptText.isEmpty()) {
        return;
    }
    m_transcript = Transcript::fromJson(text.toUtf8());
    m_transcriptText = text;
}

const TranscriptWord &TextEditSession::wordOf(const VisibleWord &word) const
{
    return m_transcript.words.at(word.word);
}

QVector<TextEditSession *> TextEditSession::clipSessions()
{
    return {this};
}

QVector<QPair<int, int>> TextEditSession::pieceSpans() const
{
    QVector<QPair<int, int>> spans;
    for (int piece : audioPieces()) {
        const int start = m_timeline->getClipPosition(piece);
        spans << qMakePair(start, start + m_timeline->getClipPlaytime(piece));
    }
    return spans;
}

std::shared_ptr<ProjectClip> TextEditSession::binClip() const
{
    return m_binId.isEmpty() ? nullptr : pCore->projectItemModel()->getClipByBinID(m_binId);
}

QVector<int> TextEditSession::audioPieces() const
{
    QVector<int> pieces;
    if (m_tag.isEmpty()) {
        return pieces;
    }
    const QByteArray tag = m_tag.toUtf8();
    for (const auto &entry : m_timeline->m_allClips) {
        const int trackId = m_timeline->getClipTrackId(entry.first);
        if (trackId < 0 || !m_timeline->isAudioTrack(trackId)) {
            continue;
        }
        const char *value = entry.second->service()->get(groupProperty);
        if (value && tag == value) {
            pieces << entry.first;
        }
    }
    std::sort(pieces.begin(), pieces.end(), [this](int a, int b) {
        const int pa = m_timeline->getClipPosition(a);
        const int pb = m_timeline->getClipPosition(b);
        return pa != pb ? pa < pb : a < b;
    });
    return pieces;
}

QVector<VisibleWord> TextEditSession::visibleWords() const
{
    struct Piece
    {
        int id;
        int position;
        int playtime;
        int first;
        int last;
        double speed;
        bool reverse;
        bool disabled;
    };
    QVector<Piece> pieces;
    for (int id : audioPieces()) {
        const auto clip = m_timeline->getClipPtr(id);
        const auto range = SilenceRemover::sourceRange(m_timeline, id);
        pieces << Piece{id,
                        m_timeline->getClipPosition(id),
                        m_timeline->getClipPlaytime(id),
                        range.first,
                        range.second,
                        std::abs(clip->getSpeed()),
                        clip->getSpeed() < 0,
                        clip->clipState() == PlaylistState::Disabled};
    }
    QVector<VisibleWord> result;
    if (pieces.isEmpty()) {
        return result;
    }
    QSet<QString> bleeps;
    const QString bleepPrefix = m_tag + QLatin1Char(':');
    for (const auto &entry : m_timeline->m_allClips) {
        const QString value = QString::fromUtf8(entry.second->service()->get(bleepProperty));
        if (value.startsWith(bleepPrefix) && m_timeline->getClipTrackId(entry.first) > -1) {
            bleeps.insert(value);
        }
    }
    const double fps = pCore->getCurrentFps();
    // Pieces by source start, with the furthest source end so far, to find a word's pieces without scanning them all
    QVector<int> bySource(pieces.size());
    std::iota(bySource.begin(), bySource.end(), 0);
    std::sort(bySource.begin(), bySource.end(), [&pieces](int a, int b) { return pieces.at(a).first < pieces.at(b).first; });
    QVector<int> reach(pieces.size());
    for (int k = 0; k < bySource.size(); ++k) {
        reach[k] = std::max(k > 0 ? reach.at(k - 1) : INT_MIN, pieces.at(bySource.at(k)).last);
    }
    QVector<int> candidates;
    for (int i = 0; i < m_transcript.words.size(); ++i) {
        const auto &w = m_transcript.words.at(i);
        const double from = w.start * fps;
        const double to = std::max(w.end * fps, from);
        // A piece can hold the word only if it starts at or before the word's end and ends after its start
        candidates.clear();
        int k = int(std::upper_bound(bySource.cbegin(), bySource.cend(), to, [&pieces](double value, int p) { return value < pieces.at(p).first; }) -
                    bySource.cbegin()) -
                1;
        for (; k >= 0 && reach.at(k) + 1 > from; --k) {
            candidates << bySource.at(k);
        }
        if (candidates.isEmpty()) {
            continue;
        }
        // Same order as the pieces, so ties go to the same piece as before
        std::sort(candidates.begin(), candidates.end());
        double inside = 0.;
        int best = -1;
        double bestShare = -1.;
        for (int p : std::as_const(candidates)) {
            const Piece &piece = pieces.at(p);
            const double share = std::min(to, double(piece.last + 1)) - std::max(from, double(piece.first));
            const bool pointInside = to == from && from >= piece.first && from < piece.last + 1;
            if (share > 0. || pointInside) {
                inside += std::max(share, 0.);
                if (share > bestShare) {
                    bestShare = share;
                    best = p;
                }
            }
        }
        if (best < 0 || (to > from && inside * 2. < to - from)) {
            continue;
        }
        // The word's timeline span inside one piece
        const auto spanIn = [from, to](const Piece &piece) {
            const double speed = piece.speed > 0. ? piece.speed : 1.;
            const double a = std::max(from, double(piece.first));
            const double b = std::max(std::min(to, double(piece.last + 1)), a);
            double tStart;
            double tEnd;
            if (piece.reverse) {
                tStart = piece.position + (piece.last + 1 - b) / speed;
                tEnd = piece.position + (piece.last + 1 - a) / speed;
            } else {
                tStart = piece.position + (a - piece.first) / speed;
                tEnd = piece.position + (b - piece.first) / speed;
            }
            const int start = std::clamp(int(std::lround(tStart)), piece.position, piece.position + piece.playtime - 1);
            return qMakePair(start, std::clamp(int(std::lround(tEnd)), start + 1, piece.position + piece.playtime));
        };
        const Piece &piece = pieces.at(best);
        VisibleWord v;
        v.word = i;
        const double speed = piece.speed > 0. ? piece.speed : 1.;
        double tStart;
        double tEnd;
        if (piece.reverse) {
            tStart = piece.position + (piece.last + 1 - to) / speed;
            tEnd = piece.position + (piece.last + 1 - from) / speed;
        } else {
            tStart = piece.position + (from - piece.first) / speed;
            tEnd = piece.position + (to - piece.first) / speed;
        }
        v.start = std::clamp(int(std::lround(tStart)), piece.position, piece.position + piece.playtime - 1);
        v.end = std::clamp(int(std::lround(tEnd)), v.start + 1, piece.position + piece.playtime);
        for (int p : std::as_const(candidates)) {
            const Piece &other = pieces.at(p);
            if (std::min(to, double(other.last + 1)) - std::max(from, double(other.first)) > 0. || other.id == piece.id) {
                v.spans << spanIn(other);
            }
        }
        v.audioClipId = piece.id;
        v.muted = piece.disabled;
        v.bleeped = v.muted && bleeps.contains(bleepKey(i));
        result << v;
    }
    std::stable_sort(result.begin(), result.end(), [](const VisibleWord &a, const VisibleWord &b) { return a.start < b.start; });
    return result;
}

int TextSession::wordAtFrame(int frame) const
{
    const auto words = visibleWords();
    for (int i = 0; i < words.size(); ++i) {
        if (frame >= words.at(i).start && frame < words.at(i).end) {
            return i;
        }
    }
    return -1;
}

int TextSession::wordStartFrame(int visibleIndex) const
{
    const auto words = visibleWords();
    return visibleIndex >= 0 && visibleIndex < words.size() ? words.at(visibleIndex).start : -1;
}

QVector<QPair<int, int>> TextEditSession::mixRegions() const
{
    QVector<QPair<int, int>> regions;
    for (int piece : audioPieces()) {
        for (int member : {piece, m_timeline->getClipSplitPartner(piece)}) {
            if (member < 0) {
                continue;
            }
            const auto mixes = m_timeline->getTrackById_const(m_timeline->getClipTrackId(member))->getMixInfo(member);
            if (mixes.first.firstClipId > -1) {
                regions << qMakePair(mixes.first.secondClipInOut.first, mixes.first.firstClipInOut.second);
            }
            if (mixes.second.secondClipId > -1) {
                regions << qMakePair(mixes.second.secondClipInOut.first, mixes.second.firstClipInOut.second);
            }
        }
    }
    return regions;
}

CutPlan TextEditSession::spread(const QVector<QPair<int, int>> &cuts) const
{
    CutPlan plan;
    for (int piece : audioPieces()) {
        const int start = m_timeline->getClipPosition(piece);
        const int end = start + m_timeline->getClipPlaytime(piece);
        QVector<FrameSpan> spans;
        for (const auto &cut : cuts) {
            const int from = std::max(cut.first, start);
            const int to = std::min(cut.second, end);
            if (to > from) {
                spans << FrameSpan{from - start, to - start};
            }
        }
        if (!spans.isEmpty()) {
            plan.spans << qMakePair(piece, spans);
        }
    }
    return plan;
}

CutPlan TextEditSession::planDelete(const QVector<int> &visibleIndexes, int margin) const
{
    const auto words = visibleWords();
    const auto pieces = audioPieces();
    if (words.isEmpty() || pieces.isEmpty()) {
        return {};
    }
    const int clipStart = m_timeline->getClipPosition(pieces.first());
    const int clipEnd = m_timeline->getClipPosition(pieces.last()) + m_timeline->getClipPlaytime(pieces.last());
    const QVector<int> skipped = wordsInMix(words, visibleIndexes);
    QVector<bool> deleted(words.size(), false);
    for (int index : visibleIndexes) {
        if (index >= 0 && index < words.size() && !skipped.contains(index)) {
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
        const int from = i > 0 ? words.at(i - 1).end + margin : clipStart;
        const int to = j + 1 < words.size() ? words.at(j + 1).start - margin : clipEnd;
        if (to > from) {
            cuts << qMakePair(from, to);
        }
        i = j;
    }
    CutPlan plan = spread(cuts);
    plan.skippedInMix = skipped;
    return plan;
}

CutPlan TextEditSession::planNoSpeech(int margin) const
{
    return spread(noSpeechSpans(margin));
}

QVector<QPair<int, int>> TextEditSession::noSpeechSpans(int margin) const
{
    const auto words = visibleWords();
    const auto pieces = audioPieces();
    if (words.isEmpty() || pieces.isEmpty()) {
        return {};
    }
    const int clipStart = m_timeline->getClipPosition(pieces.first());
    const int clipEnd = m_timeline->getClipPosition(pieces.last()) + m_timeline->getClipPlaytime(pieces.last());
    QVector<QPair<int, int>> cuts;
    cuts << qMakePair(clipStart, words.first().start - margin);
    for (int i = 1; i < words.size(); ++i) {
        if (m_transcript.words.at(words.at(i).word).sentenceStart) {
            cuts << qMakePair(words.at(i - 1).end + margin, words.at(i).start - margin);
        }
    }
    cuts << qMakePair(words.last().end + margin, clipEnd);
    cuts.erase(std::remove_if(cuts.begin(), cuts.end(), [](const QPair<int, int> &c) { return c.second <= c.first; }), cuts.end());
    return cuts;
}

TextEditResult TextEditSession::applyPlan(const CutPlan &plan, const QString &undoText, QString &message)
{
    const QString mixMessage = i18n("Words inside a mix cannot be deleted.");
    if (plan.spans.isEmpty()) {
        if (!plan.skippedInMix.isEmpty()) {
            message = mixMessage;
            return TextEditResult::SkippedMix;
        }
        return TextEditResult::Nothing;
    }
    QVector<SilenceUnit> units;
    QVector<QVector<FrameSpan>> spans;
    for (const auto &entry : plan.spans) {
        const QVector<SilenceUnit> found{unitFor(entry.first)};
        if (found.first().skip != SilenceUnit::None) {
            switch (found.first().skip) {
            case SilenceUnit::LockedPartner:
                message = i18n("The clip cannot be cut: one of its tracks is locked.");
                break;
            case SilenceUnit::TimeRemap:
                message = i18n("The clip cannot be cut: it uses time remapping.");
                break;
            default:
                message = i18n("The clip cannot be cut: its audio and video parts are not aligned.");
                break;
            }
            return TextEditResult::Refused;
        }
        units << found.first();
        spans << entry.second;
    }
    EditLog log;
    QStringList skipped;
    // Remember which word each bleep sits under, before the words move
    QMap<int, QString> bleepWords;
    for (int bleep : bleepClips()) {
        bleepWords.insert(bleep, QString::fromUtf8(m_timeline->getClipPtr(bleep)->service()->get(bleepProperty)));
    }
    if (!SilenceRemover::applyEdits(m_timeline, units, spans, SilenceAction::RippleDelete, skipped, log)) {
        message = i18n("The clip could not be cut.");
        return TextEditResult::Refused;
    }
    if (!bleepWords.isEmpty() && !followBleeps(bleepWords, log)) {
        log.undo()();
        message = i18n("The bleeps could not follow their words.");
        return TextEditResult::Refused;
    }
    if (!log.isEmpty()) {
        pCore->pushUndo(log.undo(), log.redo(), undoText);
    }
    if (!plan.skippedInMix.isEmpty()) {
        message = mixMessage;
        return TextEditResult::SkippedMix;
    }
    return log.isEmpty() ? TextEditResult::Nothing : TextEditResult::Done;
}

TextEditResult TextEditSession::deleteWords(const QVector<int> &visibleIndexes, int margin, const QString &undoText, QString &message)
{
    return applyPlan(planDelete(visibleIndexes, margin), undoText, message);
}

TextEditResult TextEditSession::removeFillers(int margin, QString &message)
{
    const auto words = visibleWords();
    QVector<int> fillers;
    for (int i = 0; i < words.size(); ++i) {
        if (Transcript::isFiller(m_transcript.words.at(words.at(i).word).text)) {
            fillers << i;
        }
    }
    return applyPlan(planDelete(fillers, margin), i18n("Remove filler words"), message);
}

QVector<int> TextEditSession::matches(const QString &query) const
{
    const auto words = visibleWords();
    QStringList texts;
    for (const auto &w : words) {
        texts << m_transcript.words.at(w.word).text;
    }
    QVector<int> result;
    for (const auto &match : Transcript::findMatches(texts, query)) {
        result << match;
    }
    return result;
}

TextEditResult TextEditSession::deleteMatches(const QString &query, int margin, QString &message)
{
    return applyPlan(planDelete(matches(query), margin), i18n("Delete all matches"), message);
}

TextEditResult TextEditSession::removeNoSpeech(int margin, QString &message)
{
    return applyPlan(planNoSpeech(margin), i18n("Remove silence"), message);
}

SilenceUnit TextEditSession::unitFor(int piece) const
{
    SilenceUnit unit;
    unit.audioClipId = piece;
    unit.memberIds << piece;
    const int partner = m_timeline->getClipSplitPartner(piece);
    if (partner > -1) {
        unit.memberIds << partner;
    }
    for (int member : std::as_const(unit.memberIds)) {
        if (m_timeline->getClipPtr(member)->hasTimeRemap()) {
            unit.skip = SilenceUnit::TimeRemap;
            return unit;
        }
    }
    for (int member : std::as_const(unit.memberIds)) {
        if (m_timeline->getTrackById_const(m_timeline->getClipTrackId(member))->isLocked()) {
            unit.skip = SilenceUnit::LockedPartner;
            return unit;
        }
    }
    if (partner > -1 && (m_timeline->getClipPosition(partner) != m_timeline->getClipPosition(piece) ||
                         m_timeline->getClipPlaytime(partner) != m_timeline->getClipPlaytime(piece))) {
        unit.skip = SilenceUnit::OffsetPartner;
    }
    return unit;
}

int TextEditSession::pieceAt(int frame) const
{
    for (int piece : audioPieces()) {
        const int start = m_timeline->getClipPosition(piece);
        if (frame >= start && frame < start + m_timeline->getClipPlaytime(piece)) {
            return piece;
        }
    }
    return -1;
}

QVector<int> TextEditSession::wordsInMix(const QVector<VisibleWord> &words, const QVector<int> &visibleIndexes) const
{
    const auto regions = mixRegions();
    QVector<int> inMix;
    for (int index : visibleIndexes) {
        if (index < 0 || index >= words.size() || inMix.contains(index)) {
            continue;
        }
        const auto &w = words.at(index);
        if (std::any_of(regions.cbegin(), regions.cend(), [&w](const QPair<int, int> &r) { return w.start < r.second && w.end > r.first; })) {
            inMix << index;
        }
    }
    std::sort(inMix.begin(), inMix.end());
    return inMix;
}

bool TextEditSession::muteInto(const QVector<VisibleWord> &targets, EditLog &log, QString &message)
{
    for (const auto &t : targets) {
        const SilenceUnit unit = unitFor(t.audioClipId);
        if (unit.skip != SilenceUnit::None) {
            message = unit.skip == SilenceUnit::LockedPartner ? i18n("The clip cannot be changed: one of its tracks is locked.")
                                                              : i18n("The clip cannot be changed here.");
            return false;
        }
    }
    const auto cutAt = [this, &log](int frame) {
        const int piece = pieceAt(frame);
        if (piece < 0 || m_timeline->getClipPosition(piece) == frame) {
            return true;
        }
        return log.record([&](Fun &undo, Fun &redo) { return TimelineFunctions::requestClipCut(m_timeline, piece, frame, undo, redo); });
    };
    // A word split by a cut plays from several pieces: silence every part of it
    for (const auto &t : targets) {
        const QVector<QPair<int, int>> spans = t.spans.isEmpty() ? QVector<QPair<int, int>>{qMakePair(t.start, t.end)} : t.spans;
        for (const auto &span : spans) {
            if (!cutAt(span.first) || !cutAt(span.second)) {
                message = i18n("The clip could not be cut.");
                return false;
            }
            const int piece = pieceAt(span.first);
            if (piece < 0) {
                message = i18n("The clip could not be cut.");
                return false;
            }
            if (m_timeline->getClipPtr(piece)->clipState() == PlaylistState::Disabled) {
                continue;
            }
            if (!log.record([&](Fun &undo, Fun &redo) { return TimelineFunctions::changeClipState(m_timeline, piece, PlaylistState::Disabled, undo, redo); })) {
                message = i18n("The clip could not be muted.");
                return false;
            }
        }
    }
    return true;
}

TextEditResult TextEditSession::muteWords(const QVector<int> &visibleIndexes, QString &message)
{
    EditLog log;
    const TextEditResult result = muteWordsInto(visibleIndexes, log, message);
    if ((result == TextEditResult::Done || result == TextEditResult::SkippedMix) && !log.isEmpty()) {
        pCore->pushUndo(log.undo(), log.redo(), i18n("Mute words"));
    }
    return result;
}

TextEditResult TextEditSession::muteWordsInto(const QVector<int> &visibleIndexes, EditLog &log, QString &message)
{
    const auto words = visibleWords();
    const QVector<int> skipped = wordsInMix(words, visibleIndexes);
    QVector<VisibleWord> targets;
    for (int index : visibleIndexes) {
        if (index >= 0 && index < words.size() && !skipped.contains(index) && !words.at(index).muted) {
            targets << words.at(index);
        }
    }
    const QString mixMessage = i18n("Words inside a mix cannot be muted or bleeped.");
    if (targets.isEmpty()) {
        if (!skipped.isEmpty()) {
            message = mixMessage;
            return TextEditResult::SkippedMix;
        }
        return TextEditResult::Nothing;
    }
    EditLog own;
    if (!muteInto(targets, own, message)) {
        own.undo()();
        return TextEditResult::Refused;
    }
    log.record([&own](Fun &undo, Fun &redo) {
        undo = own.undo();
        redo = own.redo();
        return true;
    });
    if (!skipped.isEmpty()) {
        message = mixMessage;
        return TextEditResult::SkippedMix;
    }
    return TextEditResult::Done;
}

TextEditResult TextEditSession::muteMatches(const QString &query, QString &message)
{
    return muteWords(matches(query), message);
}

QString TextEditSession::bleepKey(int word) const
{
    return QStringLiteral("%1:%2").arg(m_tag).arg(qRound64(m_transcript.words.at(word).start * 1000.));
}

TextEditResult TextEditSession::bleepWords(const QVector<int> &visibleIndexes, QString &message)
{
    EditLog log;
    const TextEditResult result = bleepWordsInto(visibleIndexes, log, message);
    if ((result == TextEditResult::Done || result == TextEditResult::SkippedMix) && !log.isEmpty()) {
        pCore->pushUndo(log.undo(), log.redo(), i18n("Bleep words"));
    }
    return result;
}

TextEditResult TextEditSession::bleepWordsInto(const QVector<int> &visibleIndexes, EditLog &outLog, QString &message)
{
    const auto words = visibleWords();
    const QVector<int> skipped = wordsInMix(words, visibleIndexes);
    QVector<VisibleWord> targets;
    for (int index : visibleIndexes) {
        if (index >= 0 && index < words.size() && !skipped.contains(index) && !words.at(index).bleeped) {
            targets << words.at(index);
        }
    }
    const QString mixMessage = i18n("Words inside a mix cannot be muted or bleeped.");
    if (targets.isEmpty()) {
        if (!skipped.isEmpty()) {
            message = mixMessage;
            return TextEditResult::SkippedMix;
        }
        return TextEditResult::Nothing;
    }
    const QString binId = BleepSource::binClipFor(KdenliveSettings::textEditBleepSound());
    if (binId.isEmpty()) {
        message = i18n("The bleep sound could not be loaded.");
        return TextEditResult::Refused;
    }
    EditLog log;
    QVector<VisibleWord> toMute;
    for (const auto &t : targets) {
        if (!t.muted) {
            toMute << t;
        }
    }
    if (!muteInto(toMute, log, message)) {
        log.undo()();
        return TextEditResult::Refused;
    }
    // The first unlocked audio track, other than the clip's own, that is free during every word
    QSet<int> ownTracks;
    for (int piece : audioPieces()) {
        ownTracks.insert(m_timeline->getClipTrackId(piece));
        const int partner = m_timeline->getClipSplitPartner(piece);
        if (partner > -1) {
            ownTracks.insert(m_timeline->getClipTrackId(partner));
        }
    }
    int bleepTrack = -1;
    for (int tid : m_timeline->getTracksIds(true)) {
        if (ownTracks.contains(tid) || m_timeline->getTrackById_const(tid)->isLocked()) {
            continue;
        }
        const bool free = std::all_of(targets.cbegin(), targets.cend(),
                                      [&](const VisibleWord &t) { return m_timeline->getItemsInRange(tid, t.start, t.end - 1, false).empty(); });
        if (free) {
            bleepTrack = tid;
            break;
        }
    }
    bool ok = true;
    if (bleepTrack < 0) {
        ok = log.record([&](Fun &undo, Fun &redo) { return m_timeline->requestTrackInsertion(0, bleepTrack, QString(), true, undo, redo); });
    }
    auto timeline = m_timeline;
    for (int i = 0; ok && i < targets.size(); ++i) {
        const auto &t = targets.at(i);
        int clipId = -1;
        const QString source = QStringLiteral("A%1/0/%2").arg(binId).arg(t.end - t.start - 1);
        ok = log.record(
            [&](Fun &undo, Fun &redo) { return m_timeline->requestClipInsertion(source, bleepTrack, t.start, clipId, false, true, false, undo, redo); });
        if (ok) {
            const QByteArray key = bleepKey(t.word).toUtf8();
            log.record([&](Fun &, Fun &redo) {
                Fun setKey = [timeline, clipId, key]() {
                    if (timeline->isClip(clipId)) {
                        timeline->getClipPtr(clipId)->service()->set(bleepProperty, key.constData());
                    }
                    return true;
                };
                setKey();
                redo = setKey;
                return true;
            });
        }
    }
    if (!ok) {
        log.undo()();
        message = i18n("The bleep could not be added.");
        return TextEditResult::Refused;
    }
    outLog.record([&log](Fun &undo, Fun &redo) {
        undo = log.undo();
        redo = log.redo();
        return true;
    });
    if (!skipped.isEmpty()) {
        message = mixMessage;
        return TextEditResult::SkippedMix;
    }
    return TextEditResult::Done;
}

TextEditResult TextEditSession::bleepMatches(const QString &query, QString &message)
{
    return bleepWords(matches(query), message);
}

QVector<int> TextEditSession::bleepClips() const
{
    QVector<int> clips;
    const QString prefix = m_tag + QLatin1Char(':');
    for (const auto &entry : m_timeline->m_allClips) {
        if (m_timeline->getClipTrackId(entry.first) > -1 && QString::fromUtf8(entry.second->service()->get(bleepProperty)).startsWith(prefix)) {
            clips << entry.first;
        }
    }
    std::sort(clips.begin(), clips.end(), [this](int a, int b) { return m_timeline->getClipPosition(a) < m_timeline->getClipPosition(b); });
    return clips;
}

bool TextEditSession::followBleeps(const QMap<int, QString> &bleepWords, EditLog &log)
{
    QMap<QString, int> startOf;
    for (const auto &v : visibleWords()) {
        startOf.insert(bleepKey(v.word), v.start);
    }
    // Remove the bleeps of deleted words first, then move the others earliest first so they never collide
    QVector<QPair<int, int>> moves;
    for (auto it = bleepWords.cbegin(); it != bleepWords.cend(); ++it) {
        const int bleep = it.key();
        if (!startOf.contains(it.value())) {
            if (!log.record([&](Fun &undo, Fun &redo) { return m_timeline->requestItemDeletion(bleep, undo, redo); })) {
                return false;
            }
        } else if (startOf.value(it.value()) != m_timeline->getClipPosition(bleep)) {
            moves << qMakePair(startOf.value(it.value()), bleep);
        }
    }
    std::sort(moves.begin(), moves.end());
    for (const auto &move : std::as_const(moves)) {
        const int bleep = move.second;
        const int track = m_timeline->getClipTrackId(bleep);
        if (!log.record([&](Fun &undo, Fun &redo) {
                return m_timeline->requestClipMove(bleep, track, move.first, false, true, true, true, undo, redo) == TimelineModel::MoveSuccess;
            })) {
            return false;
        }
    }
    return true;
}

QAction *TextEditSession::createAction(KActionCollection *collection, KActionCategory *category)
{
    auto *action = new QAction(QIcon::fromTheme(QStringLiteral("format-text-code")), i18n("Edit by Text…"), collection->parent());
    action->setToolTip(i18n("Edit the clip by deleting, muting or bleeping words of its transcript"));
    if (category) {
        category->addAction(QStringLiteral("edit_by_text"), action);
    } else {
        collection->addAction(QStringLiteral("edit_by_text"), action);
    }
    action->setEnabled(false);
    return action;
}

int TextEditSession::loadableClip(const std::shared_ptr<TimelineItemModel> &timeline, const std::unordered_set<int> &selection)
{
    if (selection.empty() || selection.size() > 2) {
        return -1;
    }
    const int first = *selection.begin();
    const int audio = audioClipFor(timeline, first);
    if (audio < 0) {
        return -1;
    }
    for (int id : selection) {
        if (id != audio && id != timeline->getClipSplitPartner(audio)) {
            return -1;
        }
    }
    return audio;
}

std::shared_ptr<TimelineItemModel> TextEditSession::timeline() const
{
    return m_timeline;
}

QVector<QPair<int, int>> TextEditSession::sourceMissingRanges() const
{
    QVector<QPair<int, int>> used;
    for (int piece : audioPieces()) {
        used << SilenceRemover::sourceRange(m_timeline, piece);
    }
    std::sort(used.begin(), used.end());
    QVector<QPair<int, int>> merged;
    for (const auto &r : std::as_const(used)) {
        if (!merged.isEmpty() && r.first <= merged.last().second + 1) {
            merged.last().second = std::max(merged.last().second, r.second);
        } else {
            merged << r;
        }
    }
    QVector<QPair<int, int>> missing;
    for (const auto &r : std::as_const(merged)) {
        missing << m_transcript.missingRanges(r.first, r.second);
    }
    return missing;
}

QVector<QPair<int, int>> TextEditSession::untranscribedSpans() const
{
    QVector<QPair<int, int>> spans;
    for (int piece : audioPieces()) {
        const auto range = SilenceRemover::sourceRange(m_timeline, piece);
        const auto clip = m_timeline->getClipPtr(piece);
        const double speed = std::abs(clip->getSpeed()) > 0. ? std::abs(clip->getSpeed()) : 1.;
        const int position = m_timeline->getClipPosition(piece);
        for (const auto &gap : m_transcript.missingRanges(range.first, range.second)) {
            int from;
            int to;
            if (clip->getSpeed() < 0) {
                from = position + int(std::lround((range.second - gap.second) / speed));
                to = position + int(std::lround((range.second + 1 - gap.first) / speed));
            } else {
                from = position + int(std::lround((gap.first - range.first) / speed));
                to = position + int(std::lround((gap.second + 1 - range.first) / speed));
            }
            if (to > from) {
                spans << qMakePair(from, to);
            }
        }
    }
    std::sort(spans.begin(), spans.end());
    return spans;
}
