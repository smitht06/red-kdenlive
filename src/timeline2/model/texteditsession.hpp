/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "editlog.hpp"
#include "silencedetector.hpp"
#include "silenceremover.hpp"
#include "textsession.hpp"
#include "transcript.hpp"

#include <QMap>
#include <QPair>

#include <QString>
#include <QVector>
#include <memory>
#include <unordered_set>

class KActionCategory;
class KActionCollection;
class ProjectClip;
class QAction;
class TimelineItemModel;

/** @brief The cuts that remove some words */
struct CutPlan
{
    /** @brief Per audio piece id, the spans to cut in frames from the piece start */
    QVector<QPair<int, QVector<FrameSpan>>> spans;
    /** @brief Indexes into visibleWords() kept because they overlap a same-track mix */
    QVector<int> skippedInMix;
};

/** @brief Binds the word-timed transcript of a clip to the pieces of one timeline clip, for the Speech Editor's timeline mode.
 *  The pieces are the timeline clips tagged with the same kdenlive:texteditgroup; cutting a clip passes the tag on. */
class TextEditSession : public TextSession
{
public:
    /** @brief The timeline clip property that tags the pieces of an edited clip */
    static const char *groupProperty;
    /** @brief The timeline clip property of a bleep clip: "<group tag>:<word start in ms>" */
    static const char *bleepProperty;

    TextEditSession(std::shared_ptr<TimelineItemModel> timeline, int clipId);
    /** @brief Registers the disabled "edit_by_text" action in @p category of @p collection, with no default shortcut */
    static QAction *createAction(KActionCollection *collection, KActionCategory *category);
    /** @brief The audio clip to load when @p selection is one clip with audio or one grouped audio/video pair, else -1 */
    static int loadableClip(const std::shared_ptr<TimelineItemModel> &timeline, const std::unordered_set<int> &selection);
    /** @brief The clip itself when it is on an audio track, else its grouped audio partner, else -1 */
    static int audioClipFor(const std::shared_ptr<TimelineItemModel> &timeline, int clipId);
    /** @brief The tag shared by the clip's pieces, empty when the clip has no audio */
    QString groupTag() const;
    /** @brief The tagged audio pieces, in timeline order */
    QVector<int> audioPieces() const;
    Transcript &transcript();
    /** @brief Reads the transcript saved on the bin clip again, as another session of the same bin clip may have added words */
    void reloadTranscript();
    std::shared_ptr<TimelineItemModel> timeline() const override;
    const TranscriptWord &wordOf(const VisibleWord &word) const override;
    /** @brief This session alone */
    QVector<TextEditSession *> clipSessions() override;
    /** @brief Source frame ranges used by the pieces that were never transcribed */
    QVector<QPair<int, int>> sourceMissingRanges() const;
    /** @brief The parts of the pieces that were never transcribed, as [start, end) timeline frames */
    QVector<QPair<int, int>> untranscribedSpans() const override;
    /** @brief The bin clip whose source was transcribed */
    std::shared_ptr<ProjectClip> binClip() const;
    /** @brief The transcript words still in the timeline, in timeline order. A partly cut word counts while at least half of it remains */
    QVector<VisibleWord> visibleWords() const override;
    /** @brief The cuts that delete visibleWords()[@p visibleIndexes]: each run of deleted words is cut from the end of the previous
     *  remaining word plus @p margin to the start of the next remaining word minus @p margin, or to the clip edge when no word
     *  remains on that side. Words overlapping a same-track mix are kept. */
    CutPlan planDelete(const QVector<int> &visibleIndexes, int margin) const;
    /** @brief The cuts that remove every "No speech" span: the gaps between sentences and before the first and after the last word */
    CutPlan planNoSpeech(int margin) const;

    /** @brief Ripple-deletes visibleWords()[@p visibleIndexes] from the clip and its partner as one undo entry named @p undoText.
     *  Returns Refused, with @p message saying why, when a piece cannot be edited; nothing is changed then. */
    TextEditResult deleteWords(const QVector<int> &visibleIndexes, int margin, const QString &undoText, QString &message) override;
    /** @brief Ripple-deletes every filler word, as one undo entry "Remove filler words" */
    TextEditResult removeFillers(int margin, QString &message) override;
    /** @brief Ripple-deletes every match of @p query, as one undo entry "Delete all matches" */
    TextEditResult deleteMatches(const QString &query, int margin, QString &message) override;
    /** @brief Ripple-deletes every "No speech" span, as one undo entry "Remove silence" */
    TextEditResult removeNoSpeech(int margin, QString &message) override;
    /** @brief The "No speech" spans planNoSpeech() cuts, as [start, end) timeline frames */
    QVector<QPair<int, int>> noSpeechSpans(int margin) const;
    /** @brief The [start, end) timeline frames of each audio piece, in timeline order */
    QVector<QPair<int, int>> pieceSpans() const;
    /** @brief Silences visibleWords()[@p visibleIndexes]: the clip and its partner are cut at each word's edges and the word's audio
     *  piece is disabled, as one undo entry "Mute words". Words overlapping a same-track mix are skipped. */
    TextEditResult muteWords(const QVector<int> &visibleIndexes, QString &message) override;
    /** @brief Does what muteWords() does, recording the edits in @p log instead of pushing an undo entry.
     *  On Refused its own edits are already undone. */
    TextEditResult muteWordsInto(const QVector<int> &visibleIndexes, EditLog &log, QString &message);
    /** @brief Mutes every match of @p query */
    TextEditResult muteMatches(const QString &query, QString &message) override;
    /** @brief Mutes visibleWords()[@p visibleIndexes] and puts a bleep clip under each on a free audio track (a new one when none is
     *  free), as one undo entry "Bleep words" */
    TextEditResult bleepWords(const QVector<int> &visibleIndexes, QString &message) override;
    /** @brief Does what bleepWords() does, recording the edits in @p log instead of pushing an undo entry.
     *  On Refused its own edits are already undone. */
    TextEditResult bleepWordsInto(const QVector<int> &visibleIndexes, EditLog &log, QString &message);
    /** @brief The bleep clips of this clip that are in the timeline, in timeline order */
    QVector<int> bleepClips() const;
    /** @brief Bleeps every match of @p query */
    TextEditResult bleepMatches(const QString &query, QString &message) override;
    /** @brief Indexes into visibleWords() of every match of @p query */
    QVector<int> matches(const QString &query) const override;

protected:
    /** @brief The group tag stored on @p clipId, empty if none */
    static QString tagOf(const std::shared_ptr<TimelineItemModel> &timeline, int clipId);
    /** @brief Same-track mix regions of the pieces and their partners, as [start, end) timeline frames */
    QVector<QPair<int, int>> mixRegions() const;
    /** @brief Spreads timeline cuts [start, end) over the audio pieces */
    CutPlan spread(const QVector<QPair<int, int>> &cuts) const;
    /** @brief The piece and its partner as one edit unit, whatever the piece's state; skip says why it cannot be edited */
    SilenceUnit unitFor(int piece) const;
    /** @brief The tagged audio piece playing at @p frame, -1 if none */
    int pieceAt(int frame) const;
    /** @brief Words of @p visibleIndexes that overlap a same-track mix, sorted */
    QVector<int> wordsInMix(const QVector<VisibleWord> &words, const QVector<int> &visibleIndexes) const;
    /** @brief Muted words: cuts @p targets out as pieces and disables them, recording every edit in @p log */
    bool muteInto(const QVector<VisibleWord> &targets, EditLog &log, QString &message);
    /** @brief The key a bleep clip uses for transcript word @p word */
    QString bleepKey(int word) const;
    /** @brief After a ripple, moves each bleep in @p bleepWords (clip id → its word's key) under its word, or deletes it when the
     *  word is gone, recording the edits in @p log */
    bool followBleeps(const QMap<int, QString> &bleepWords, EditLog &log);
    /** @brief Ripple-deletes the spans of @p plan as one undo entry */
    TextEditResult applyPlan(const CutPlan &plan, const QString &undoText, QString &message);
    std::shared_ptr<TimelineItemModel> m_timeline;
    QString m_tag;
    QString m_binId;
    Transcript m_transcript;
    /** @brief The stored transcript text m_transcript was read from */
    QString m_transcriptText;
};
