/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "transcript.hpp"

#include <QPair>
#include <QString>
#include <QVector>
#include <memory>

class TextEditSession;
class TimelineItemModel;

/** @brief A transcript word that is still in the timeline */
struct VisibleWord
{
    /** @brief Index in the transcript's words */
    int word{-1};
    /** @brief Timeline frames, end exclusive */
    int start{0};
    int end{0};
    /** @brief The audio piece the word plays from */
    int audioClipId{-1};
    /** @brief The word's timeline span in every piece it plays from, end exclusive */
    QVector<QPair<int, int>> spans;
    bool muted{false};
    bool bleeped{false};
    /** @brief Index into clipSessions() of the clip the word belongs to */
    int session{0};
};

enum class TextEditResult { Done, Nothing, SkippedMix, Refused };

/** @brief Where a clip's words start in a sequence transcript */
struct ClipDivider
{
    /** @brief Timeline frame the divider seeks to */
    int frame{0};
    QString name;
    /** @brief The clip's file in the bin */
    QString binId;
    /** @brief False for clips that cannot be transcribed, such as nested sequences */
    bool transcribable{true};
    /** @brief Index into visibleWords() of the first word after the divider, -1 when the clip shows no words */
    int firstWord{-1};
};

/** @brief What the Speech Editor's timeline mode edits: one timeline clip, or a whole sequence */
class TextSession
{
public:
    virtual ~TextSession() = default;
    virtual std::shared_ptr<TimelineItemModel> timeline() const = 0;
    /** @brief The transcript words still in the timeline, in the order they play */
    virtual QVector<VisibleWord> visibleWords() const = 0;
    /** @brief The transcript word behind @p word */
    virtual const TranscriptWord &wordOf(const VisibleWord &word) const = 0;
    /** @brief The parts of the clips that were never transcribed, as [start, end) timeline frames */
    virtual QVector<QPair<int, int>> untranscribedSpans() const = 0;
    /** @brief Clip dividers, in the order they appear in the transcript; none in per-clip mode */
    virtual QVector<ClipDivider> dividers() const { return {}; }
    /** @brief The per-clip sessions whose transcripts make up this one */
    virtual QVector<TextEditSession *> clipSessions() = 0;
    /** @brief Indexes into visibleWords() of every match of @p query */
    virtual QVector<int> matches(const QString &query) const = 0;
    virtual TextEditResult deleteWords(const QVector<int> &visibleIndexes, int margin, const QString &undoText, QString &message) = 0;
    virtual TextEditResult removeFillers(int margin, QString &message) = 0;
    virtual TextEditResult deleteMatches(const QString &query, int margin, QString &message) = 0;
    virtual TextEditResult removeNoSpeech(int margin, QString &message) = 0;
    virtual TextEditResult muteWords(const QVector<int> &visibleIndexes, QString &message) = 0;
    virtual TextEditResult muteMatches(const QString &query, QString &message) = 0;
    virtual TextEditResult bleepWords(const QVector<int> &visibleIndexes, QString &message) = 0;
    virtual TextEditResult bleepMatches(const QString &query, QString &message) = 0;

    /** @brief Index into visibleWords() of the word playing at timeline @p frame, -1 if none */
    int wordAtFrame(int frame) const;
    /** @brief First timeline frame of visibleWords()[@p visibleIndex] */
    int wordStartFrame(int visibleIndex) const;
};
