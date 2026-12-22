/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "transcript.hpp"
#include "bin/projectclip.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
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
