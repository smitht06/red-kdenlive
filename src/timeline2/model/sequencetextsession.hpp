/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "definitions.h"
#include "editlog.hpp"
#include "textsession.hpp"

#include <QPair>
#include <QString>
#include <QVector>
#include <memory>
#include <vector>

class KActionCategory;
class KActionCollection;
class QAction;
class TextEditSession;
class TimelineItemModel;

/** @brief The cuts that delete some words of a sequence transcript, as timeline spans through every track */
struct SequenceCutPlan
{
    /** @brief [start, end) timeline frames, sorted, not overlapping */
    QVector<QPair<int, int>> spans;
    /** @brief Indexes into visibleWords() kept because their cut would cross a mix */
    QVector<int> skippedInMix;
    /** @brief A locked track the cuts would touch, -1 if none */
    int lockedTrack{-1};
};

/** @brief The whole open sequence as one transcript: the words of every clip on the speech tracks, in the order they play.
 *  Deleting words cuts that time out of every track. */
class SequenceTextSession : public TextSession
{
public:
    /** @brief The audio track property that stores the speech tick: "1" ticked, "0" unticked, absent = never seen */
    static const char *speechProperty;

    /** @brief True for a clip made from a media file with audio: nested sequences and playlists cannot be transcribed */
    static bool isTranscribable(ClipType::ProducerType type, bool hasAudio);
    /** @brief Registers the "edit_sequence_by_text" action in @p category of @p collection, with no default shortcut */
    static QAction *createAction(KActionCollection *collection, KActionCategory *category);

    explicit SequenceTextSession(std::shared_ptr<TimelineItemModel> timeline);
    ~SequenceTextSession() override;

    /** @brief The sequence's audio tracks, top to bottom */
    QVector<int> audioTracks() const;
    bool isSpeechTrack(int trackId) const;
    void setSpeechTrack(int trackId, bool on);
    /** @brief Ticks audio tracks that hold clips for the first time and rebuilds the clip sessions */
    void sync();
    /** @brief The clip session with group tag @p tag, nullptr if none */
    TextEditSession *clipSession(const QString &tag);

    /** @brief The cuts that delete visibleWords()[@p visibleIndexes]: each run of deleted words is cut from the end of the previous
     *  remaining word plus @p margin, or the start of the piece holding the run's first word if later, to the start of the next
     *  remaining word minus @p margin, or the end of the piece holding its last word if earlier. A run whose cut would cross a
     *  mix on any track is kept. */
    SequenceCutPlan planDelete(const QVector<int> &visibleIndexes, int margin) const;

    /** @brief Cuts every span (timeline frames) out of every track, latest first, moving guides and subtitles with them;
     *  the edits are recorded in @p log. On failure its own edits are undone and it returns false. */
    bool cutInto(const QVector<QPair<int, int>> &spans, EditLog &log);

    std::shared_ptr<TimelineItemModel> timeline() const override;
    QVector<VisibleWord> visibleWords() const override;
    const TranscriptWord &wordOf(const VisibleWord &word) const override;
    QVector<QPair<int, int>> untranscribedSpans() const override;
    QVector<ClipDivider> dividers() const override;
    QVector<TextEditSession *> clipSessions() override;
    QVector<int> matches(const QString &query) const override;
    TextEditResult deleteWords(const QVector<int> &visibleIndexes, int margin, const QString &undoText, QString &message) override;
    TextEditResult removeFillers(int margin, QString &message) override;
    TextEditResult deleteMatches(const QString &query, int margin, QString &message) override;
    TextEditResult removeNoSpeech(int margin, QString &message) override;
    TextEditResult muteWords(const QVector<int> &visibleIndexes, QString &message) override;
    TextEditResult muteMatches(const QString &query, QString &message) override;
    TextEditResult bleepWords(const QVector<int> &visibleIndexes, QString &message) override;
    TextEditResult bleepMatches(const QString &query, QString &message) override;

private:
    /** @brief Gives untagged pieces that continue the recording of the clip before them on the track that clip's tag */
    void joinPieces(QVector<int> clips);
    std::shared_ptr<TimelineItemModel> m_timeline;
    std::vector<std::unique_ptr<TextEditSession>> m_clips;
    /** @brief True when @p clipId is a bleep clip */
    bool isBleep(int clipId) const;
    /** @brief Same-track mix regions of every track, as timeline frames */
    QVector<QPair<int, int>> mixRegions() const;
    /** @brief A locked track holding an item that ends after @p start, -1 if none */
    int lockedTrackFrom(int start) const;
    /** @brief visibleWords() indexes as indexes into each clip session's own visibleWords() */
    QVector<QVector<int>> localIndexes(const QVector<int> &visibleIndexes) const;
    /** @brief Mutes or bleeps the words in their own clips, as one undo entry */
    TextEditResult silenceWords(const QVector<int> &visibleIndexes, bool bleep, QString &message);
    /** @brief Removes the guides in [@p from, @p to) and moves the later ones back by the cut length */
    bool cutGuides(int from, int to, double fps, Fun &undo, Fun &redo);
    /** @brief Deletes, shortens and moves subtitles for a cut of [@p from, @p to) */
    bool cutSubtitles(int from, int to, Fun &undo, Fun &redo);
};
