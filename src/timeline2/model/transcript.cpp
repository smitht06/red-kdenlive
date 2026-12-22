/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "transcript.hpp"
#include "bin/projectclip.h"
#include "kdenlivesettings.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>

const QString Transcript::property = QStringLiteral("kdenlive:timelinetranscript");

namespace {
QString engineName(SpeechEngine engine)
{
    switch (engine) {
    case SpeechEngine::Whisper:
        return QStringLiteral("whisper");
    case SpeechEngine::Vosk:
        return QStringLiteral("vosk");
    default:
        return QString();
    }
}

SpeechEngine engineFromName(const QString &name)
{
    if (name == QLatin1String("whisper")) {
        return SpeechEngine::Whisper;
    }
    if (name == QLatin1String("vosk")) {
        return SpeechEngine::Vosk;
    }
    return SpeechEngine::None;
}
} // namespace

QByteArray Transcript::toJson() const
{
    QJsonArray ranges;
    for (const auto &range : covered) {
        ranges.append(QJsonArray({range.first, range.second}));
    }
    QJsonArray list;
    for (const auto &w : words) {
        QJsonObject o;
        o.insert(QStringLiteral("t"), w.text);
        o.insert(QStringLiteral("s"), w.start);
        o.insert(QStringLiteral("e"), w.end);
        if (w.sentenceStart) {
            o.insert(QStringLiteral("n"), true);
        }
        list.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("engine"), engineName(engine));
    root.insert(QStringLiteral("covered"), ranges);
    root.insert(QStringLiteral("words"), list);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

Transcript Transcript::fromJson(const QByteArray &json)
{
    Transcript t;
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root.isEmpty()) {
        return t;
    }
    t.engine = engineFromName(root.value(QStringLiteral("engine")).toString());
    for (const auto &value : root.value(QStringLiteral("covered")).toArray()) {
        const QJsonArray range = value.toArray();
        if (range.size() == 2) {
            t.covered << qMakePair(range.at(0).toInt(), range.at(1).toInt());
        }
    }
    for (const auto &value : root.value(QStringLiteral("words")).toArray()) {
        const QJsonObject o = value.toObject();
        TranscriptWord w;
        w.text = o.value(QStringLiteral("t")).toString();
        w.start = o.value(QStringLiteral("s")).toDouble();
        w.end = o.value(QStringLiteral("e")).toDouble();
        w.sentenceStart = o.value(QStringLiteral("n")).toBool();
        t.words << w;
    }
    return t;
}

QVector<QPair<int, int>> Transcript::missingRanges(int sourceIn, int sourceOut) const
{
    QVector<QPair<int, int>> missing;
    int cursor = sourceIn;
    for (const auto &range : covered) {
        if (range.second < cursor) {
            continue;
        }
        if (range.first > sourceOut) {
            break;
        }
        if (range.first > cursor) {
            missing << qMakePair(cursor, range.first - 1);
        }
        cursor = range.second + 1;
        if (cursor > sourceOut) {
            break;
        }
    }
    if (cursor <= sourceOut) {
        missing << qMakePair(cursor, sourceOut);
    }
    return missing;
}

void Transcript::merge(const QVector<TranscriptWord> &newWords, QPair<int, int> range, double fps)
{
    const double from = range.first / fps;
    const double to = (range.second + 1) / fps;
    words.erase(std::remove_if(words.begin(), words.end(), [&](const TranscriptWord &w) { return w.start >= from && w.start < to; }), words.end());
    words << newWords;
    std::stable_sort(words.begin(), words.end(), [](const TranscriptWord &a, const TranscriptWord &b) { return a.start < b.start; });
    covered << range;
    std::sort(covered.begin(), covered.end());
    QVector<QPair<int, int>> merged;
    for (const auto &r : std::as_const(covered)) {
        if (!merged.isEmpty() && r.first <= merged.last().second + 1) {
            merged.last().second = std::max(merged.last().second, r.second);
        } else {
            merged << r;
        }
    }
    covered = merged;
}

Transcript Transcript::load(const std::shared_ptr<ProjectClip> &clip)
{
    if (!clip) {
        return {};
    }
    return fromJson(clip->getProducerProperty(property).toUtf8());
}

void Transcript::save(const std::shared_ptr<ProjectClip> &clip) const
{
    if (clip) {
        clip->setProducerProperty(property, QString::fromUtf8(toJson()));
    }
}

SpeechEngine Transcript::chooseEngine(bool whisperReady, bool voskReady)
{
    if (whisperReady) {
        return SpeechEngine::Whisper;
    }
    return voskReady ? SpeechEngine::Vosk : SpeechEngine::None;
}

bool Transcript::offerWhisperInstall(SpeechEngine chosen)
{
    return chosen == SpeechEngine::Vosk;
}

QVector<TranscriptWord> Transcript::parseVosk(const QByteArray &json, double offsetSec)
{
    QVector<TranscriptWord> words;
    const QJsonArray result = QJsonDocument::fromJson(json).object().value(QStringLiteral("result")).toArray();
    for (const auto &value : result) {
        const QJsonObject o = value.toObject();
        TranscriptWord w;
        w.text = o.value(QStringLiteral("word")).toString();
        w.start = o.value(QStringLiteral("start")).toDouble() + offsetSec;
        w.end = o.value(QStringLiteral("end")).toDouble() + offsetSec;
        w.sentenceStart = words.isEmpty();
        if (!w.text.isEmpty()) {
            words << w;
        }
    }
    return words;
}

QVector<TranscriptWord> Transcript::parseWhisper(const QString &lines, double offsetSec)
{
    QVector<TranscriptWord> words;
    bool newSentence = true;
    for (const QString &line : lines.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        if (!line.startsWith(QLatin1Char('[')) || !line.contains(QLatin1Char('>')) || !line.contains(QLatin1Char(']'))) {
            continue;
        }
        const QString text = line.section(QLatin1Char(']'), 1).trimmed();
        if (text.isEmpty()) {
            newSentence = true;
            continue;
        }
        TranscriptWord w;
        w.text = text;
        w.start = line.section(QLatin1Char('['), 1).section(QLatin1Char('>'), 0, 0).toDouble() + offsetSec;
        w.end = line.section(QLatin1Char('>'), 1).section(QLatin1Char(']'), 0, 0).toDouble() + offsetSec;
        w.sentenceStart = newSentence;
        newSentence = false;
        words << w;
    }
    return words;
}

QStringList Transcript::jobArguments(SpeechEngine engine, const QString &script, const QString &source, double inSec, double outSec, const QString &model,
                                     const QString &modelDir, const QString &language, const QString &tmpWav)
{
    // The scripts read --out_point as a duration (ffmpeg -t), and report times from the in point
    const QString in = QStringLiteral("--in_point=%1").arg(inSec);
    const QString duration = QStringLiteral("--out_point=%1").arg(outSec - inSec);
    if (engine == SpeechEngine::Whisper) {
        // Always transcribe: translated words would not match the audio they are cut from
        QStringList args{script,
                         QStringLiteral("--src=\"%1\"").arg(source),
                         QStringLiteral("--model=%1").arg(model),
                         QStringLiteral("--task=transcribe"),
                         QStringLiteral("--language=%1").arg(language),
                         QStringLiteral("--ffmpeg_path=%1").arg(KdenliveSettings::ffmpegpath())};
        if (!KdenliveSettings::whisperDevice().isEmpty()) {
            args << QStringLiteral("--device=%1").arg(KdenliveSettings::whisperDevice());
        }
        args << in << duration << QStringLiteral("--temporary_file=%1").arg(tmpWav);
        return args;
    }
    return {
        script,  QStringLiteral("--model_directory=%1").arg(modelDir), QStringLiteral("--model=%1").arg(model), QStringLiteral("--src=\"%1\"").arg(source), in,
        duration};
}

QString Transcript::normalized(const QString &word)
{
    int first = 0;
    int last = int(word.size()) - 1;
    while (first <= last && !word.at(first).isLetterOrNumber()) {
        ++first;
    }
    while (last >= first && !word.at(last).isLetterOrNumber()) {
        --last;
    }
    return word.mid(first, last - first + 1).toLower();
}

bool Transcript::isFiller(const QString &word)
{
    static const QRegularExpression fillers(QStringLiteral("^(u+m+|u+h+|e+r+m*|a+h+|h+m+|m{2,})$"));
    return fillers.match(normalized(word)).hasMatch();
}

QVector<QVector<int>> Transcript::findMatches(const QStringList &words, const QString &query)
{
    QStringList wanted;
    for (const QString &part : query.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        const QString n = normalized(part);
        if (!n.isEmpty()) {
            wanted << n;
        }
    }
    QVector<QVector<int>> matches;
    if (wanted.isEmpty()) {
        return matches;
    }
    QStringList plain;
    plain.reserve(words.size());
    for (const QString &w : words) {
        plain << normalized(w);
    }
    for (int i = 0; i + wanted.size() <= plain.size(); ++i) {
        bool same = true;
        for (int j = 0; j < wanted.size() && same; ++j) {
            same = plain.at(i + j) == wanted.at(j);
        }
        if (same) {
            QVector<int> match;
            for (int j = 0; j < wanted.size(); ++j) {
                match << i + j;
            }
            matches << match;
            i += int(wanted.size()) - 1;
        }
    }
    return matches;
}

QVector<TranscriptWord> Transcript::parseVoskOutput(const QByteArray &output, double offsetSec)
{
    QVector<TranscriptWord> words;
    int depth = 0;
    int start = -1;
    bool inString = false;
    bool escaped = false;
    for (int i = 0; i < output.size(); ++i) {
        const char ch = output.at(i);
        if (inString) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                inString = false;
            }
            continue;
        }
        if (ch == '"' && depth > 0) {
            inString = true;
        } else if (ch == '{') {
            if (depth++ == 0) {
                start = i;
            }
        } else if (ch == '}' && depth > 0) {
            if (--depth == 0 && start >= 0) {
                words << parseVosk(output.mid(start, i - start + 1), offsetSec);
                start = -1;
            }
        }
    }
    return words;
}
