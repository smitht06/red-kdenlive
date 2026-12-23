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
#include "timeline2/model/sequencetextsession.hpp"
#include "timeline2/model/texteditsession.hpp"
#include "timeline2/model/timelinefunctions.hpp"

namespace {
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

QStringList texts(SequenceTextSession &s)
{
    QStringList result;
    for (const auto &v : s.visibleWords()) {
        result << s.wordOf(v).text;
    }
    return result;
}
} // namespace

TEST_CASE("SQ-4 audio tracks with clips start ticked, empty ones not", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("one")}), f.audioTracks.at(0), 0);
    f.insertAudio(f.clipSaying({QStringLiteral("two")}), f.audioTracks.at(1), 0);
    SequenceTextSession s(f.timeline);
    CHECK(s.audioTracks().size() == 3);
    CHECK(s.isSpeechTrack(f.audioTracks.at(0)));
    CHECK(s.isSpeechTrack(f.audioTracks.at(1)));
    CHECK_FALSE(s.isSpeechTrack(f.audioTracks.at(2)));
}

TEST_CASE("SQ-5 unticking a track takes its words out of the transcript", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("speech")}), f.audioTracks.at(0), 0);
    f.insertAudio(f.clipSaying({QStringLiteral("lyrics")}), f.audioTracks.at(1), 0);
    SequenceTextSession s(f.timeline);
    CHECK(texts(s).contains(QStringLiteral("lyrics")));
    s.setSpeechTrack(f.audioTracks.at(1), false);
    CHECK(texts(s) == QStringList{QStringLiteral("speech")});
}

TEST_CASE("SQ-32 a track that gets its first clip starts ticked; an unticked one stays unticked", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("one")}), f.audioTracks.at(0), 0);
    f.insertAudio(f.clipSaying({QStringLiteral("two")}), f.audioTracks.at(1), 0);
    SequenceTextSession s(f.timeline);
    s.setSpeechTrack(f.audioTracks.at(1), false);
    f.insertAudio(f.clipSaying({QStringLiteral("three")}), f.audioTracks.at(2), 0);
    f.insertAudio(f.clipSaying({QStringLiteral("four")}), f.audioTracks.at(1), 600);
    s.sync();
    CHECK(s.isSpeechTrack(f.audioTracks.at(2)));
    CHECK_FALSE(s.isSpeechTrack(f.audioTracks.at(1)));
    CHECK(texts(s).contains(QStringLiteral("three")));
    CHECK_FALSE(texts(s).contains(QStringLiteral("four")));
}

TEST_CASE("SQ-6 the ticks are stored on the tracks and read back by a new session", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("one")}), f.audioTracks.at(0), 0);
    f.insertAudio(f.clipSaying({QStringLiteral("two")}), f.audioTracks.at(1), 0);
    {
        SequenceTextSession s(f.timeline);
        s.setSpeechTrack(f.audioTracks.at(1), false);
    }
    CHECK(f.timeline->getTrackProperty(f.audioTracks.at(1), QString::fromUtf8(SequenceTextSession::speechProperty)).toString() == QLatin1String("0"));
    SequenceTextSession again(f.timeline);
    CHECK(again.isSpeechTrack(f.audioTracks.at(0)));
    CHECK_FALSE(again.isSpeechTrack(f.audioTracks.at(1)));
}

TEST_CASE("SQ-7 clips read in timeline order, each after a divider with its name", "[sequencetext]")
{
    SequenceFixture f;
    const QString hello = f.clipSaying({QStringLiteral("hello")});
    const QString world = f.clipSaying({QStringLiteral("world")});
    f.insertAudio(world, f.audioTracks.at(0), 600);
    f.insertAudio(hello, f.audioTracks.at(0), 0);
    SequenceTextSession s(f.timeline);
    CHECK(texts(s) == QStringList({QStringLiteral("hello"), QStringLiteral("world")}));
    const auto dividers = s.dividers();
    REQUIRE(dividers.size() == 2);
    CHECK(dividers.at(0).frame == 0);
    CHECK(dividers.at(0).name == f.binModel->getClipByBinID(hello)->clipName());
    CHECK(dividers.at(1).frame == 600);
    CHECK(dividers.at(1).name == f.binModel->getClipByBinID(world)->clipName());
    CHECK(dividers.at(0).transcribable);
}

TEST_CASE("SQ-9 words of two tracks merge by start time", "[sequencetext]")
{
    SequenceFixture f;
    const QString a = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    f.setWords(a, {QStringLiteral("one"), QStringLiteral("three")}, {{25, 35}, {75, 85}});
    const QString b = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    f.setWords(b, {QStringLiteral("two")}, {{50, 60}});
    f.insertAudio(a, f.audioTracks.at(0), 0);
    f.insertAudio(b, f.audioTracks.at(1), 0);
    SequenceTextSession s(f.timeline);
    CHECK(texts(s) == QStringList({QStringLiteral("one"), QStringLiteral("two"), QStringLiteral("three")}));
}

TEST_CASE("SQ-10 a clip with a saved transcript needs no transcription", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("saved")}), f.audioTracks.at(0), 0);
    SequenceTextSession s(f.timeline);
    REQUIRE(s.clipSessions().size() == 1);
    CHECK(s.clipSessions().first()->sourceMissingRanges().isEmpty());
    CHECK(texts(s) == QStringList{QStringLiteral("saved")});
}

TEST_CASE("SQ-11 a clip deleted in the timeline leaves the transcript until undo", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("stay")}), f.audioTracks.at(0), 0);
    const int gone = f.insertAudio(f.clipSaying({QStringLiteral("gone")}), f.audioTracks.at(0), 600);
    SequenceTextSession s(f.timeline);
    REQUIRE(f.timeline->requestItemDeletion(gone));
    CHECK(texts(s) == QStringList{QStringLiteral("stay")});
    CHECK(s.dividers().size() == 1);
    f.undoStack->undo();
    CHECK(texts(s) == QStringList({QStringLiteral("stay"), QStringLiteral("gone")}));
    CHECK(s.dividers().size() == 2);
}

TEST_CASE("SQ-31 only media clips with audio can be transcribed", "[sequencetext]")
{
    CHECK(SequenceTextSession::isTranscribable(ClipType::AV, true));
    CHECK(SequenceTextSession::isTranscribable(ClipType::Audio, true));
    CHECK_FALSE(SequenceTextSession::isTranscribable(ClipType::Timeline, true));
    CHECK_FALSE(SequenceTextSession::isTranscribable(ClipType::Playlist, true));
    CHECK_FALSE(SequenceTextSession::isTranscribable(ClipType::AV, false));
}

TEST_CASE("A split clip with pieces on two speech tracks is one clip session", "[sequencetext]")
{
    SequenceFixture f;
    const QString bin = f.clipSaying({QStringLiteral("first"), QStringLiteral("second")});
    const int clip = f.insertAudio(bin, f.audioTracks.at(0), 0);
    TextEditSession tagger(f.timeline, clip);
    REQUIRE(TimelineFunctions::requestClipCut(f.timeline, clip, 40));
    const int right = f.timeline->getClipByPosition(f.audioTracks.at(0), 45);
    REQUIRE(right > -1);
    REQUIRE(f.timeline->requestClipMove(right, f.audioTracks.at(1), 40));
    SequenceTextSession s(f.timeline);
    CHECK(s.clipSessions().size() == 1);
    CHECK(texts(s) == QStringList({QStringLiteral("first"), QStringLiteral("second")}));
}

TEST_CASE("Bleep clips give no words, no divider and no speech track", "[sequencetext]")
{
    SequenceFixture f;
    const int clip = f.insertAudio(f.clipSaying({QStringLiteral("darn")}), f.audioTracks.at(0), 0);
    {
        TextEditSession single(f.timeline, clip);
        QString message;
        REQUIRE(single.bleepWords({0}, message) == TextEditResult::Done);
    }
    SequenceTextSession s(f.timeline);
    CHECK(s.clipSessions().size() == 1);
    CHECK(s.dividers().size() == 1);
    for (int tid : s.audioTracks()) {
        if (tid != f.audioTracks.at(0)) {
            CHECK_FALSE(s.isSpeechTrack(tid));
        }
    }
}

namespace {
QVector<int> videoTracks(const std::shared_ptr<TimelineItemModel> &timeline)
{
    QVector<int> tracks;
    for (int tid : timeline->getTracksIds(false)) {
        tracks << tid;
    }
    std::sort(tracks.begin(), tracks.end(), [&timeline](int a, int b) { return timeline->getTrackPosition(a) < timeline->getTrackPosition(b); });
    return tracks;
}
} // namespace

TEST_CASE("A deleted word is cut from the previous word's end to the next word's start, with the margin", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}), f.audioTracks.at(0), 0, 200);
    SequenceTextSession s(f.timeline);
    // Words at 25-35, 50-60, 75-85
    const SequenceCutPlan middle = s.planDelete({1}, 2);
    CHECK(middle.spans == QVector<QPair<int, int>>{{37, 73}});
    CHECK(middle.lockedTrack == -1);
    // The last word of the clip is cut to the clip's end
    const SequenceCutPlan last = s.planDelete({2}, 2);
    CHECK(last.spans == QVector<QPair<int, int>>{{62, 200}});
    // The first word is cut from the clip's start
    const SequenceCutPlan first = s.planDelete({0}, 2);
    CHECK(first.spans == QVector<QPair<int, int>>{{0, 48}});
}

TEST_CASE("SQ-18 a cut that would touch a locked track is refused", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}), f.audioTracks.at(0), 0, 200);
    const QString color = KdenliveTests::createProducer(pCore->getProjectProfile(), "red", f.binModel, 300);
    const int v2 = videoTracks(f.timeline).last();
    int title = -1;
    REQUIRE(f.timeline->requestClipInsertion(color, v2, 0, title));
    f.timeline->setTrackLockedState(v2, true);
    SequenceTextSession s(f.timeline);
    const SequenceCutPlan plan = s.planDelete({1}, 2);
    CHECK(plan.lockedTrack == v2);
}

TEST_CASE("SQ-19 a word whose cut would cross a mix on another track is kept", "[sequencetext]")
{
    SequenceFixture f;
    const QString speech = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    f.setWords(speech, {QStringLiteral("before"), QStringLiteral("across"), QStringLiteral("after"), QStringLiteral("last")},
               {{20, 30}, {95, 105}, {170, 180}, {220, 230}});
    f.insertAudio(speech, f.audioTracks.at(0), 0, 300);
    const QString color = KdenliveTests::createProducer(pCore->getProjectProfile(), "blue", f.binModel, 300);
    const int v1 = videoTracks(f.timeline).first();
    int c1 = -1;
    int c2 = -1;
    REQUIRE(f.timeline->requestClipInsertion(color, v1, 0, c1));
    REQUIRE(f.timeline->requestItemResize(c1, 100, true, true) == 100);
    REQUIRE(f.timeline->requestClipInsertion(color, v1, 100, c2));
    REQUIRE(f.timeline->requestItemResize(c2, 100, true, true) == 100);
    REQUIRE(f.timeline->mixClip(c2));
    SequenceTextSession s(f.timeline);
    const SequenceCutPlan plan = s.planDelete({1}, 2);
    CHECK(plan.spans.isEmpty());
    CHECK(plan.skippedInMix == QVector<int>{1});
    // A word away from the mix is still cut
    CHECK(s.planDelete({3}, 2).spans == QVector<QPair<int, int>>{{182, 300}});
}
