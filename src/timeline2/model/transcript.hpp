/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include <QByteArray>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>

class ProjectClip;

/** @brief One recognised word, timed in seconds of the source file */
struct TranscriptWord
{
    QString text;
    double start{0.};
    double end{0.};
    /** @brief True for the first word of a sentence */
    bool sentenceStart{false};
};

enum class SpeechEngine { None, Whisper, Vosk };

/** @brief The word-timed transcript of a clip's source, as used by the Speech Editor's timeline mode.
 *  It is stored as JSON in its own bin clip property, apart from the bin-mode transcript. */
class Transcript
{
public:
    /** @brief The bin clip property holding the transcript */
    static const QString property;

    SpeechEngine engine{SpeechEngine::None};
    /** @brief Words sorted by start time */
    QVector<TranscriptWord> words;
    /** @brief Transcribed source frames, inclusive, sorted and merged */
    QVector<QPair<int, int>> covered;

    QByteArray toJson() const;
    static Transcript fromJson(const QByteArray &json);
    /** @brief The parts of source frames [@p sourceIn, @p sourceOut] that were never transcribed */
    QVector<QPair<int, int>> missingRanges(int sourceIn, int sourceOut) const;
    /** @brief Adds the words transcribed for source frames @p range, replacing any words already in that range */
    void merge(const QVector<TranscriptWord> &newWords, QPair<int, int> range, double fps);
    /** @brief Reads the transcript stored on @p clip; empty when there is none */
    static Transcript load(const std::shared_ptr<ProjectClip> &clip);
    /** @brief Stores the transcript on @p clip, without an undo entry */
    void save(const std::shared_ptr<ProjectClip> &clip) const;

    /** @brief Whisper when it is ready, else VOSK when it is ready, else None */
    static SpeechEngine chooseEngine(bool whisperReady, bool voskReady);
    /** @brief True when the user should be offered to install Whisper, because VOSK was used instead */
    static bool offerWhisperInstall(SpeechEngine chosen);
    /** @brief Words of one VOSK JSON result; the first word starts a sentence. Times are shifted by @p offsetSec */
    static QVector<TranscriptWord> parseVosk(const QByteArray &json, double offsetSec);
    /** @brief Words of a VOSK run's whole output: one sentence per JSON result object; other printed lines are ignored */
    static QVector<TranscriptWord> parseVoskOutput(const QByteArray &output, double offsetSec);
    /** @brief Words of Whisper's "[start>end]text" lines; a line without text starts a sentence. Times are shifted by @p offsetSec */
    static QVector<TranscriptWord> parseWhisper(const QString &lines, double offsetSec);
    /** @brief The speech script arguments that transcribe source seconds [@p inSec, @p outSec] of @p source */
    static QStringList jobArguments(SpeechEngine engine, const QString &script, const QString &source, double inSec, double outSec, const QString &model,
                                    const QString &modelDir, const QString &language, const QString &tmpWav);

    /** @brief @p word in lower case, without the punctuation around it */
    static QString normalized(const QString &word);
    /** @brief True for a filler sound: um, uh, er, erm, ah, hmm, mm and their stretched spellings */
    static bool isFiller(const QString &word);
    /** @brief Every run of consecutive @p words equal to the words of @p query, ignoring case and punctuation; each match lists word indexes */
    static QVector<QVector<int>> findMatches(const QStringList &words, const QString &query);
};
