/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "catch.hpp"
#include "test_utils.hpp"
// test specific headers
#include "bin/projectclip.h"
#include "core.h"
#include "doc/docundostack.hpp"
#include "doc/kdenlivedoc.h"
#include "timeline2/model/transcript.hpp"

/** @brief A project with three audio tracks and helpers to put transcribed clips on them */
struct SequenceFixture
{
    std::shared_ptr<ProjectItemModel> binModel;
    std::shared_ptr<DocUndoStack> undoStack;
    std::unique_ptr<KdenliveDoc> document;
    std::shared_ptr<TimelineItemModel> timeline;
    QVector<int> audioTracks;
    double fps{25.};

    SequenceFixture()
    {
        binModel = pCore->projectItemModel();
        binModel->clean();
        undoStack = std::make_shared<DocUndoStack>(nullptr);
        document.reset(new KdenliveDoc(undoStack, {2, 2}));
        pCore->projectManager()->testSetDocument(document.get());
        QDateTime documentDate = QDateTime::currentDateTime();
        KdenliveTests::updateTimeline(false, QString(), QString(), documentDate, 0);
        timeline = document->getTimeline(document->uuid());
        pCore->projectManager()->testSetActiveTimeline(timeline);
        int extra = -1;
        REQUIRE(timeline->requestTrackInsertion(-1, extra, QString(), true));
        for (int tid : timeline->getTracksIds(true)) {
            audioTracks << tid;
        }
        std::sort(audioTracks.begin(), audioTracks.end(), [this](int a, int b) { return timeline->getTrackPosition(a) > timeline->getTrackPosition(b); });
        REQUIRE(audioTracks.size() == 3);
        fps = pCore->getCurrentFps();
    }
    ~SequenceFixture()
    {
        timeline.reset();
        pCore->projectManager()->closeCurrentDocument(false, false);
    }

    // A new bin clip of 500 frames whose transcript is @p texts, word i from source frame 25 + 25 i, 10 frames long
    QString clipSaying(const QStringList &texts)
    {
        const QString binId = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), binModel, 500);
        QVector<QPair<int, int>> frames;
        for (int i = 0; i < texts.size(); ++i) {
            frames << qMakePair(25 + 25 * i, 35 + 25 * i);
        }
        setWords(binId, texts, frames);
        return binId;
    }

    // Stores @p texts at source frame ranges @p frames (end exclusive) as @p binId's transcript
    void setWords(const QString &binId, const QStringList &texts, const QVector<QPair<int, int>> &frames)
    {
        Transcript t;
        t.engine = SpeechEngine::Vosk;
        QVector<TranscriptWord> words;
        for (int i = 0; i < texts.size(); ++i) {
            TranscriptWord w;
            w.text = texts.at(i);
            w.start = frames.at(i).first / fps;
            w.end = frames.at(i).second / fps;
            w.sentenceStart = i == 0;
            words << w;
        }
        t.merge(words, qMakePair(0, 499), fps);
        t.save(binModel->getClipByBinID(binId));
    }

    // Puts @p binId's audio alone on audio track @p track at @p position, trimmed to @p length frames when given
    int insertAudio(const QString &binId, int track, int position, int length = -1)
    {
        int clip = -1;
        REQUIRE(timeline->requestClipInsertion(binId, track, position, clip, true, true, false));
        const int partner = timeline->getClipSplitPartner(clip);
        if (partner > -1) {
            REQUIRE(timeline->requestClipUngroup(clip));
            REQUIRE(timeline->requestItemDeletion(partner));
        }
        if (length > 0) {
            REQUIRE(timeline->requestItemResize(clip, length, true, true) == length);
        }
        return clip;
    }
};
