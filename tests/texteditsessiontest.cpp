/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "catch.hpp"
#include "test_utils.hpp"
// test specific headers
#include "bin/projectclip.h"
#include "core.h"
#include "doc/docundostack.hpp"
#include "doc/kdenlivedoc.h"
#include "timeline2/model/texteditsession.hpp"
#include "timeline2/model/timelinefunctions.hpp"

namespace {
struct TextFixture
{
    std::shared_ptr<ProjectItemModel> binModel;
    std::shared_ptr<DocUndoStack> undoStack;
    std::unique_ptr<KdenliveDoc> document;
    std::shared_ptr<TimelineItemModel> timeline;
    QString binId;
    int tidVideo{-1};
    double fps{25.};

    TextFixture()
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
        tidVideo = timeline->getTrackIndexFromPosition(2);
        binId = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), binModel, 500);
        QMap<int, QString> audioInfo;
        audioInfo.insert(1, QStringLiteral("stream1"));
        KdenliveTests::setAudioTargets(timeline, audioInfo);
        fps = pCore->getCurrentFps();
    }
    ~TextFixture()
    {
        timeline.reset();
        pCore->projectManager()->closeCurrentDocument(false, false);
    }

    // Inserts an A/V clip on the video track, returns {video, audio}
    std::pair<int, int> insertAV(int position)
    {
        int video = -1;
        REQUIRE(timeline->requestClipInsertion(binId, tidVideo, position, video));
        int audio = timeline->getClipSplitPartner(video);
        REQUIRE(audio > -1);
        return {video, audio};
    }

    // Stores a transcript with one word per frame range (source frames, end exclusive)
    void setWords(const QVector<QPair<int, int>> &frames)
    {
        Transcript t;
        t.engine = SpeechEngine::Vosk;
        QVector<TranscriptWord> words;
        int n = 0;
        for (const auto &f : frames) {
            TranscriptWord w;
            w.text = QStringLiteral("w%1").arg(n++);
            w.start = f.first / fps;
            w.end = f.second / fps;
            w.sentenceStart = words.isEmpty();
            words << w;
        }
        t.merge(words, qMakePair(0, 499), fps);
        t.save(binModel->getClipByBinID(binId));
    }
};

int pieceAt(TextEditSession &s, const std::shared_ptr<TimelineItemModel> &timeline, int frame)
{
    for (int piece : s.audioPieces()) {
        const int start = timeline->getClipPosition(piece);
        if (frame >= start && frame < start + timeline->getClipPlaytime(piece)) {
            return piece;
        }
    }
    return -1;
}

QStringList visibleTexts(TextEditSession &s)
{
    QStringList result;
    for (const auto &v : s.visibleWords()) {
        result << s.transcript().words.at(v.word).text;
    }
    return result;
}
} // namespace

TEST_CASE("TE-3 the video part opens the transcript of its audio partner", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {30, 40}});
    auto av = f.insertAV(100);
    REQUIRE(TextEditSession::audioClipFor(f.timeline, av.first) == av.second);
    REQUIRE(TextEditSession::audioClipFor(f.timeline, av.second) == av.second);
    TextEditSession session(f.timeline, av.first);
    REQUIRE_FALSE(session.groupTag().isEmpty());
    REQUIRE(session.audioPieces() == QVector<int>({av.second}));
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("w0"), QStringLiteral("w1")}));
    const auto words = session.visibleWords();
    REQUIRE(words.at(0).start == 110);
    REQUIRE(words.at(0).end == 120);
    REQUIRE(words.at(0).audioClipId == av.second);
    REQUIRE(session.wordAtFrame(115) == 0);
    REQUIRE(session.wordAtFrame(125) == -1);
    REQUIRE(session.wordStartFrame(1) == 130);
    // Opening the audio part again reuses the same tag
    TextEditSession again(f.timeline, av.second);
    REQUIRE(again.groupTag() == session.groupTag());
}

TEST_CASE("TE-24 TE-25 words cut in the timeline disappear and undo brings them back", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {30, 40}, {50, 60}});
    auto av = f.insertAV(100);
    TextEditSession session(f.timeline, av.first);
    REQUIRE(TimelineFunctions::requestClipCut(f.timeline, av.second, 125));
    REQUIRE(TimelineFunctions::requestClipCut(f.timeline, pieceAt(session, f.timeline, 145), 145));
    int middle = -1;
    for (int piece : session.audioPieces()) {
        if (f.timeline->getClipPosition(piece) == 125) {
            middle = piece;
        }
    }
    REQUIRE(middle > -1);
    REQUIRE(f.timeline->requestItemDeletion(middle));
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("w0"), QStringLiteral("w2")}));
    f.undoStack->undo();
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}));
}

TEST_CASE("TE-26 trimming the clip end hides the words in the trimmed part", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {300, 320}, {450, 460}});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.second);
    REQUIRE(f.timeline->requestItemResize(av.second, 425, true) > -1);
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("w0"), QStringLiteral("w1")}));
}

TEST_CASE("TE-27 the pieces of a cut clip stay part of it, in timeline order", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {30, 40}, {50, 60}});
    auto av = f.insertAV(100);
    TextEditSession session(f.timeline, av.first);
    REQUIRE(TimelineFunctions::requestClipCut(f.timeline, av.second, 125));
    REQUIRE(TimelineFunctions::requestClipCut(f.timeline, pieceAt(session, f.timeline, 145), 145));
    const auto pieces = session.audioPieces();
    REQUIRE(pieces.size() == 3);
    REQUIRE(f.timeline->getClipPosition(pieces.at(0)) == 100);
    REQUIRE(f.timeline->getClipPosition(pieces.at(1)) == 125);
    REQUIRE(f.timeline->getClipPosition(pieces.at(2)) == 145);
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("w0"), QStringLiteral("w1"), QStringLiteral("w2")}));
}

TEST_CASE("TE-28 a partly cut word shows while half of it remains", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {30, 40}});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.second);
    // Keep source frames 14..33: 60% of w0 and 40% of w1
    REQUIRE(f.timeline->requestItemResize(av.second, 34, true) > -1);
    REQUIRE(f.timeline->requestItemResize(av.second, 20, false) > -1);
    REQUIRE(f.timeline->getClipIn(av.second) == 14);
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("w0")}));
}

TEST_CASE("TE-29 deleting the whole clip empties the transcript until undo", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {30, 40}});
    auto av = f.insertAV(100);
    TextEditSession session(f.timeline, av.first);
    REQUIRE(f.timeline->requestItemDeletion(av.first));
    REQUIRE(session.visibleWords().isEmpty());
    f.undoStack->undo();
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("w0"), QStringLiteral("w1")}));
}

TEST_CASE("Words of a 200% clip map to half the timeline distance", "[textedit]")
{
    TextFixture f;
    f.binId = KdenliveTests::createAVProducer(pCore->getProjectProfile(), f.binModel);
    f.setWords({{20, 30}});
    auto av = f.insertAV(100);
    REQUIRE(f.timeline->requestClipTimeWarp(av.second, 200., false, true));
    TextEditSession session(f.timeline, av.second);
    INFO("position " << f.timeline->getClipPosition(av.second) << " in " << f.timeline->getClipIn(av.second) << " playtime "
                     << f.timeline->getClipPlaytime(av.second) << " pieces " << session.audioPieces().size());
    const auto words = session.visibleWords();
    REQUIRE(words.size() == 1);
    REQUIRE(words.at(0).start == 110);
    REQUIRE(words.at(0).end == 115);
}
