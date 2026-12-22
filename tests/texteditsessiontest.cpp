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
#include "kdenlivesettings.h"
#include "timeline2/model/texteditsession.hpp"
#include "timeline2/model/timelinefunctions.hpp"

#include <KLocalizedString>
#include <QFile>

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

    // Stores a transcript of the given words, each 10 frames long and 15 frames apart from source frame 15
    void setTexts(const QStringList &texts)
    {
        Transcript t;
        QVector<TranscriptWord> words;
        for (int i = 0; i < texts.size(); ++i) {
            TranscriptWord w;
            w.text = texts.at(i);
            w.start = (15 + i * 15) / fps;
            w.end = (25 + i * 15) / fps;
            w.sentenceStart = i == 0;
            words << w;
        }
        t.merge(words, qMakePair(0, 499), fps);
        t.save(binModel->getClipByBinID(binId));
    }

    // Puts a clip on an audio track other than @p audioTrack, returns its id
    int insertMusic(int audioTrack, int position)
    {
        int musicTrack = -1;
        for (int tid : timeline->getTracksIds(true)) {
            if (tid != audioTrack) {
                musicTrack = tid;
            }
        }
        REQUIRE(musicTrack > -1);
        int music = -1;
        REQUIRE(timeline->requestClipInsertion(binId, musicTrack, position, music, true, true, false));
        if (timeline->getClipSplitPartner(music) > -1) {
            const int other = timeline->getClipSplitPartner(music);
            REQUIRE(timeline->requestClipUngroup(music));
            REQUIRE(timeline->requestItemDeletion(other));
        }
        return music;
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

namespace {
QVector<FrameSpan> spansOf(const CutPlan &plan, int pieceId)
{
    for (const auto &entry : plan.spans) {
        if (entry.first == pieceId) {
            return entry.second;
        }
    }
    return {};
}

bool sameSpans(const QVector<FrameSpan> &a, const QVector<QPair<int, int>> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (int i = 0; i < a.size(); ++i) {
        if (a.at(i).start != b.at(i).first || a.at(i).end != b.at(i).second) {
            return false;
        }
    }
    return true;
}
} // namespace

TEST_CASE("TE-13 a deletion keeps the margin next to the remaining words", "[textedit]")
{
    TextFixture f;
    // w0's last frame is 100, w2 starts at 130
    f.setWords({{90, 101}, {110, 120}, {130, 140}});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.second);
    const CutPlan plan = session.planDelete({1}, 2);
    REQUIRE(plan.skippedInMix.isEmpty());
    REQUIRE(plan.spans.size() == 1);
    REQUIRE(sameSpans(spansOf(plan, av.second), {{103, 128}}));
}

TEST_CASE("TE-16 deleting the first word cuts from the clip start", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {30, 40}});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.second);
    REQUIRE(sameSpans(spansOf(session.planDelete({0}, 2), av.second), {{0, 28}}));
    // and the last word cuts to the clip end
    REQUIRE(sameSpans(spansOf(session.planDelete({1}, 2), av.second), {{22, 500}}));
}

TEST_CASE("TE-17 nothing is cut when the margins cover the word", "[textedit]")
{
    TextFixture f;
    f.setWords({{90, 100}, {100, 103}, {103, 113}});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.second);
    REQUIRE(session.planDelete({1}, 2).spans.isEmpty());
}

TEST_CASE("A cut across two pieces is split per piece and skips what lies between them", "[textedit]")
{
    TextFixture f;
    f.setWords({{30, 40}, {45, 48}, {62, 65}, {75, 85}});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.second);
    REQUIRE(TimelineFunctions::requestClipCut(f.timeline, av.second, 50));
    REQUIRE(TimelineFunctions::requestClipCut(f.timeline, pieceAt(session, f.timeline, 60), 60));
    REQUIRE(f.timeline->requestItemDeletion(pieceAt(session, f.timeline, 55)));
    const auto pieces = session.audioPieces();
    REQUIRE(pieces.size() == 2);
    const CutPlan plan = session.planDelete({1, 2}, 2);
    REQUIRE(sameSpans(spansOf(plan, pieces.at(0)), {{42, 50}}));
    REQUIRE(sameSpans(spansOf(plan, pieces.at(1)), {{0, 13}}));
}

TEST_CASE("No-speech spans are the gaps between sentences and at the clip edges", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {30, 40}, {60, 70}});
    {
        // w2 starts a new sentence
        Transcript t = Transcript::load(f.binModel->getClipByBinID(f.binId));
        t.words[2].sentenceStart = true;
        t.save(f.binModel->getClipByBinID(f.binId));
    }
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.second);
    REQUIRE(sameSpans(spansOf(session.planNoSpeech(2), av.second), {{0, 8}, {42, 58}, {72, 500}}));
}

TEST_CASE("TE-21 TE-22 words inside a mix are kept and reported", "[textedit]")
{
    TextFixture f;
    auto av1 = f.insertAV(100);
    REQUIRE(f.timeline->requestItemResize(av1.first, 80, true, true) == 80);
    auto av2 = f.insertAV(180);
    REQUIRE(f.timeline->requestItemResize(av2.first, 100, true, true) == 100);
    REQUIRE(f.timeline->requestItemResize(av2.first, 90, false, true) == 90);
    REQUIRE(f.timeline->requestItemResize(av1.first, 90, true, true) == 90);
    REQUIRE(f.timeline->mixClip(av2.first));
    const int mixStart = f.timeline->getClipPosition(av2.first);
    // Words of av1 in source frames (av1 starts at 100 with in point 0): w2 lies inside the mix
    f.setWords({{40, 50}, {60, 70}, {mixStart - 100 + 1, mixStart - 100 + 3}});
    TextEditSession session(f.timeline, av1.second);
    REQUIRE(session.visibleWords().size() == 3);
    // TE-21 the word inside the mix alone
    const CutPlan alone = session.planDelete({2}, 2);
    REQUIRE(alone.spans.isEmpty());
    REQUIRE(alone.skippedInMix == QVector<int>({2}));
    // TE-22 three words, the last one inside the mix
    const CutPlan three = session.planDelete({0, 1, 2}, 2);
    REQUIRE(three.skippedInMix == QVector<int>({2}));
    const auto spans = spansOf(three, av1.second);
    REQUIRE(spans.size() == 1);
    REQUIRE(spans.at(0).start == 0);
    REQUIRE(spans.at(0).end == mixStart - 100 + 1 - 2);
}

namespace {
int totalPlaytime(TextEditSession &s, const std::shared_ptr<TimelineItemModel> &timeline)
{
    int total = 0;
    for (int piece : s.audioPieces()) {
        total += timeline->getClipPlaytime(piece);
    }
    return total;
}
} // namespace

TEST_CASE("TE-13 TE-14 deleting a word ripples the clip's tracks only", "[textedit]")
{
    TextFixture f;
    f.setWords({{90, 101}, {110, 120}, {130, 140}});
    auto av = f.insertAV(0);
    auto next = f.insertAV(500);
    const int music = f.insertMusic(f.timeline->getClipTrackId(av.second), 150);
    const int musicLength = f.timeline->getClipPlaytime(music);
    TextEditSession session(f.timeline, av.first);
    const int undoCount = f.undoStack->count();
    QString message;
    REQUIRE(session.deleteWords({1}, 2, i18n("Delete words"), message) == TextEditResult::Done);
    REQUIRE(f.undoStack->count() == undoCount + 1);
    REQUIRE(totalPlaytime(session, f.timeline) == 475);
    REQUIRE(f.timeline->getClipPosition(next.first) == 475);
    REQUIRE(f.timeline->getClipPosition(next.second) == 475);
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("w0"), QStringLiteral("w2")}));
    // TE-14 the music on the other audio track does not move
    REQUIRE(f.timeline->getClipPosition(music) == 150);
    REQUIRE(f.timeline->getClipPlaytime(music) == musicLength);
    REQUIRE(f.timeline->checkConsistency());
}

TEST_CASE("TE-15 each deletion is its own undo step", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {30, 40}, {50, 60}, {70, 80}});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.first);
    const int undoCount = f.undoStack->count();
    QString message;
    REQUIRE(session.deleteWords({1}, 2, i18n("Delete words"), message) == TextEditResult::Done);
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("w0"), QStringLiteral("w2"), QStringLiteral("w3")}));
    REQUIRE(session.deleteWords({1}, 2, i18n("Delete words"), message) == TextEditResult::Done);
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("w0"), QStringLiteral("w3")}));
    REQUIRE(f.undoStack->count() == undoCount + 2);
    f.undoStack->undo();
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("w0"), QStringLiteral("w2"), QStringLiteral("w3")}));
}

TEST_CASE("TE-23 a deletion on a locked track is refused", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {30, 40}, {50, 60}});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.first);
    f.timeline->setTrackLockedState(f.timeline->getClipTrackId(av.second), true);
    const int undoCount = f.undoStack->count();
    QString message;
    REQUIRE(session.deleteWords({1}, 2, i18n("Delete words"), message) == TextEditResult::Refused);
    REQUIRE_FALSE(message.isEmpty());
    REQUIRE(f.undoStack->count() == undoCount);
    REQUIRE(f.timeline->getClipPlaytime(av.second) == 500);
    REQUIRE(visibleTexts(session).size() == 3);
}

TEST_CASE("TE-31 Remove filler words deletes them all in one undo step", "[textedit]")
{
    TextFixture f;
    QStringList texts;
    for (int i = 0; i < 12; ++i) {
        texts << QStringLiteral("word%1").arg(i) << (i % 2 ? QStringLiteral("Um,") : QStringLiteral("uhh"));
    }
    f.setTexts(texts);
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.first);
    const int undoCount = f.undoStack->count();
    QString message;
    REQUIRE(session.removeFillers(2, message) == TextEditResult::Done);
    REQUIRE(f.undoStack->count() == undoCount + 1);
    const QStringList left = visibleTexts(session);
    REQUIRE(left.size() == 12);
    REQUIRE(std::none_of(left.cbegin(), left.cend(), [](const QString &w) { return Transcript::isFiller(w); }));
    f.undoStack->undo();
    REQUIRE(visibleTexts(session) == texts);
}

TEST_CASE("TE-32 Remove silence cuts every no-speech span in one undo step", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {22, 30}, {60, 70}, {100, 110}});
    {
        Transcript t = Transcript::load(f.binModel->getClipByBinID(f.binId));
        t.words[2].sentenceStart = true;
        t.words[3].sentenceStart = true;
        t.save(f.binModel->getClipByBinID(f.binId));
    }
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.first);
    const int undoCount = f.undoStack->count();
    QString message;
    REQUIRE(session.removeNoSpeech(2, message) == TextEditResult::Done);
    REQUIRE(f.undoStack->count() == undoCount + 1);
    // Spans [0,8) [32,58) [72,98) [112,500) are gone
    REQUIRE(totalPlaytime(session, f.timeline) == 500 - 8 - 26 - 26 - 388);
    REQUIRE(visibleTexts(session).size() == 4);
    f.undoStack->undo();
    REQUIRE(totalPlaytime(session, f.timeline) == 500);
}

TEST_CASE("TE-37 Delete all matches removes every match in one undo step", "[textedit]")
{
    TextFixture f;
    QStringList texts;
    for (int i = 0; i < 7; ++i) {
        texts << QStringLiteral("word%1").arg(i) << QStringLiteral("Darn!");
    }
    f.setTexts(texts);
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.first);
    const int undoCount = f.undoStack->count();
    QString message;
    REQUIRE(session.deleteMatches(QStringLiteral("darn"), 2, message) == TextEditResult::Done);
    REQUIRE(f.undoStack->count() == undoCount + 1);
    REQUIRE(visibleTexts(session).size() == 7);
    REQUIRE_FALSE(visibleTexts(session).contains(QStringLiteral("Darn!")));
    f.undoStack->undo();
    REQUIRE(visibleTexts(session) == texts);
}

namespace {
int disabledPieces(TextEditSession &s, const std::shared_ptr<TimelineItemModel> &timeline)
{
    int count = 0;
    for (int piece : s.audioPieces()) {
        if (KdenliveTests::getClipPtr(timeline, piece)->clipState() == PlaylistState::Disabled) {
            ++count;
        }
    }
    return count;
}

QStringList mutedTexts(TextEditSession &s)
{
    QStringList result;
    for (const auto &v : s.visibleWords()) {
        if (v.muted) {
            result << s.transcript().words.at(v.word).text;
        }
    }
    return result;
}
} // namespace

TEST_CASE("TE-38 TE-39 muting all matches silences the words without moving anything", "[textedit]")
{
    TextFixture f;
    QStringList texts;
    for (int i = 0; i < 3; ++i) {
        texts << QStringLiteral("word%1").arg(i) << QStringLiteral("darn");
    }
    f.setTexts(texts);
    auto av = f.insertAV(0);
    auto next = f.insertAV(500);
    TextEditSession session(f.timeline, av.first);
    const int undoCount = f.undoStack->count();
    QString message;
    REQUIRE(session.muteMatches(QStringLiteral("darn"), message) == TextEditResult::Done);
    REQUIRE(f.undoStack->count() == undoCount + 1);
    REQUIRE(mutedTexts(session) == QStringList({QStringLiteral("darn"), QStringLiteral("darn"), QStringLiteral("darn")}));
    REQUIRE(disabledPieces(session, f.timeline) == 3);
    // Every muted piece lines up with its word; the video stays enabled
    for (const auto &v : session.visibleWords()) {
        if (v.muted) {
            REQUIRE(f.timeline->getClipPosition(v.audioClipId) == v.start);
            REQUIRE(f.timeline->getClipPosition(v.audioClipId) + f.timeline->getClipPlaytime(v.audioClipId) == v.end);
            const int video = f.timeline->getClipSplitPartner(v.audioClipId);
            REQUIRE(video > -1);
            REQUIRE(KdenliveTests::getClipPtr(f.timeline, video)->clipState() != PlaylistState::Disabled);
        }
    }
    REQUIRE(totalPlaytime(session, f.timeline) == 500);
    REQUIRE(f.timeline->getClipPosition(next.first) == 500);
    REQUIRE(visibleTexts(session) == texts);
    // TE-39 one undo restores the audio
    f.undoStack->undo();
    REQUIRE(disabledPieces(session, f.timeline) == 0);
    REQUIRE(mutedTexts(session).isEmpty());
}

TEST_CASE("TE-41 muting selected words mutes only those", "[textedit]")
{
    TextFixture f;
    f.setTexts({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.first);
    QString message;
    REQUIRE(session.muteWords({1, 2}, message) == TextEditResult::Done);
    REQUIRE(mutedTexts(session) == QStringList({QStringLiteral("b"), QStringLiteral("c")}));
}

TEST_CASE("TE-40 a muted word can be deleted like any other", "[textedit]")
{
    TextFixture f;
    f.setTexts({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.first);
    QString message;
    REQUIRE(session.muteWords({1}, message) == TextEditResult::Done);
    REQUIRE(session.deleteWords({1}, 2, i18n("Delete words"), message) == TextEditResult::Done);
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("a"), QStringLiteral("c")}));
    REQUIRE(disabledPieces(session, f.timeline) == 0);
    REQUIRE(f.timeline->checkConsistency());
}

TEST_CASE("TE-51 mute skips a word inside a mix", "[textedit]")
{
    TextFixture f;
    auto av1 = f.insertAV(100);
    REQUIRE(f.timeline->requestItemResize(av1.first, 80, true, true) == 80);
    auto av2 = f.insertAV(180);
    REQUIRE(f.timeline->requestItemResize(av2.first, 100, true, true) == 100);
    REQUIRE(f.timeline->requestItemResize(av2.first, 90, false, true) == 90);
    REQUIRE(f.timeline->requestItemResize(av1.first, 90, true, true) == 90);
    REQUIRE(f.timeline->mixClip(av2.first));
    const int mixStart = f.timeline->getClipPosition(av2.first);
    f.setWords({{40, 50}, {mixStart - 100 + 1, mixStart - 100 + 3}});
    TextEditSession session(f.timeline, av1.second);
    QString message;
    REQUIRE(session.muteWords({0, 1}, message) == TextEditResult::SkippedMix);
    REQUIRE_FALSE(message.isEmpty());
    REQUIRE(mutedTexts(session) == QStringList({QStringLiteral("w0")}));
}

namespace {
QVector<int> bleepClips(TextEditSession &s, const std::shared_ptr<TimelineItemModel> &)
{
    return s.bleepClips();
}

QStringList bleepedTexts(TextEditSession &s)
{
    QStringList result;
    for (const auto &v : s.visibleWords()) {
        if (v.bleeped) {
            result << s.transcript().words.at(v.word).text;
        }
    }
    return result;
}
} // namespace

TEST_CASE("TE-42 TE-44 TE-46 bleeping all matches puts a bleep under each word, undone in one step", "[textedit]")
{
    TextFixture f;
    KdenliveSettings::setTextEditBleepSound(QString());
    QStringList texts;
    for (int i = 0; i < 3; ++i) {
        texts << QStringLiteral("word%1").arg(i) << QStringLiteral("darn");
    }
    f.setTexts(texts);
    auto av = f.insertAV(0);
    const int audioTrack = f.timeline->getClipTrackId(av.second);
    const int music = f.insertMusic(audioTrack, 600);
    const int tracksBefore = f.timeline->getTracksCount();
    TextEditSession session(f.timeline, av.first);
    const int undoCount = f.undoStack->count();
    QString message;
    const auto result = session.bleepMatches(QStringLiteral("darn"), message);
    INFO(message.toStdString());
    REQUIRE(result == TextEditResult::Done);
    REQUIRE(f.undoStack->count() == undoCount + 1);
    REQUIRE(bleepedTexts(session) == QStringList({QStringLiteral("darn"), QStringLiteral("darn"), QStringLiteral("darn")}));
    const auto bleeps = bleepClips(session, f.timeline);
    REQUIRE(bleeps.size() == 3);
    int n = 0;
    for (const auto &v : session.visibleWords()) {
        if (!v.bleeped) {
            continue;
        }
        const int bleep = bleeps.at(n++);
        REQUIRE(f.timeline->getClipPosition(bleep) == v.start);
        REQUIRE(f.timeline->getClipPlaytime(bleep) == v.end - v.start);
        REQUIRE(f.timeline->getClipTrackId(bleep) != audioTrack);
        REQUIRE(f.timeline->isAudioTrack(f.timeline->getClipTrackId(bleep)));
        REQUIRE(f.timeline->getClipSplitPartner(bleep) == -1);
    }
    // TE-46 the bleep plays the built-in tone
    const auto bin = f.binModel->getClipByBinID(f.timeline->getClipBinId(bleeps.first()));
    REQUIRE(bin);
    QFile mlt(bin->url());
    REQUIRE(mlt.open(QIODevice::ReadOnly));
    REQUIRE(QString::fromUtf8(mlt.readAll()).contains(QStringLiteral("tone")));
    // No other clip moved and the clip kept its length
    REQUIRE(f.timeline->getClipPosition(music) == 600);
    REQUIRE(totalPlaytime(session, f.timeline) == 500);
    REQUIRE(f.timeline->getTracksCount() == tracksBefore);
    // TE-44 one undo removes the bleeps and the mute
    f.undoStack->undo();
    REQUIRE(bleepClips(session, f.timeline).isEmpty());
    REQUIRE(bleepedTexts(session).isEmpty());
    REQUIRE(disabledPieces(session, f.timeline) == 0);
}

TEST_CASE("TE-43 TE-44 a new audio track is added when none is free, and undo removes it", "[textedit]")
{
    TextFixture f;
    KdenliveSettings::setTextEditBleepSound(QString());
    f.setTexts({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")});
    auto av = f.insertAV(0);
    const int audioTrack = f.timeline->getClipTrackId(av.second);
    // The other audio track is busy during the words
    f.insertMusic(audioTrack, 0);
    const int tracksBefore = f.timeline->getTracksCount();
    TextEditSession session(f.timeline, av.first);
    QString message;
    REQUIRE(session.bleepWords({1}, message) == TextEditResult::Done);
    REQUIRE(f.timeline->getTracksCount() == tracksBefore + 1);
    const auto bleeps = bleepClips(session, f.timeline);
    REQUIRE(bleeps.size() == 1);
    f.undoStack->undo();
    REQUIRE(f.timeline->getTracksCount() == tracksBefore);
    REQUIRE(bleepClips(session, f.timeline).isEmpty());
}

TEST_CASE("A locked free audio track is not used for bleeps", "[textedit]")
{
    TextFixture f;
    KdenliveSettings::setTextEditBleepSound(QString());
    f.setTexts({QStringLiteral("a"), QStringLiteral("b")});
    auto av = f.insertAV(0);
    const int audioTrack = f.timeline->getClipTrackId(av.second);
    for (int tid : f.timeline->getTracksIds(true)) {
        if (tid != audioTrack) {
            f.timeline->setTrackLockedState(tid, true);
        }
    }
    const int tracksBefore = f.timeline->getTracksCount();
    TextEditSession session(f.timeline, av.first);
    QString message;
    REQUIRE(session.bleepWords({1}, message) == TextEditResult::Done);
    REQUIRE(f.timeline->getTracksCount() == tracksBefore + 1);
}

TEST_CASE("TE-45 TE-47 bleeping a selected word uses the chosen sound", "[textedit]")
{
    TextFixture f;
    const QString sound = sourcesPath + QStringLiteral("/small.mkv");
    KdenliveSettings::setTextEditBleepSound(sound);
    f.setTexts({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.first);
    QString message;
    REQUIRE(session.bleepWords({1}, message) == TextEditResult::Done);
    REQUIRE(bleepedTexts(session) == QStringList({QStringLiteral("b")}));
    const auto bleeps = bleepClips(session, f.timeline);
    REQUIRE(bleeps.size() == 1);
    const auto bin = f.binModel->getClipByBinID(f.timeline->getClipBinId(bleeps.first()));
    QFile mlt(bin->url());
    REQUIRE(mlt.open(QIODevice::ReadOnly));
    REQUIRE(QString::fromUtf8(mlt.readAll()).contains(sound));
    KdenliveSettings::setTextEditBleepSound(QString());
}

TEST_CASE("TE-49 a bleep follows its word when an earlier part is deleted", "[textedit]")
{
    TextFixture f;
    KdenliveSettings::setTextEditBleepSound(QString());
    f.setTexts({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d"), QStringLiteral("darn")});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.first);
    QString message;
    REQUIRE(session.bleepWords({4}, message) == TextEditResult::Done);
    const auto bleeps = session.bleepClips();
    REQUIRE(bleeps.size() == 1);
    const int bleep = bleeps.first();
    const int bleepTrack = f.timeline->getClipTrackId(bleep);
    // A music clip on the bleep track, after the bleep
    int music = -1;
    REQUIRE(f.timeline->requestClipInsertion(QStringLiteral("A%1/0/49").arg(f.binId), bleepTrack, 300, music, true, true, false));
    const int musicPos = f.timeline->getClipPosition(music);
    REQUIRE(session.deleteWords({1, 2}, 2, i18n("Delete words"), message) == TextEditResult::Done);
    const auto words = session.visibleWords();
    const VisibleWord &darn = words.last();
    REQUIRE(darn.bleeped);
    REQUIRE(f.timeline->getClipPosition(bleep) == darn.start);
    REQUIRE(f.timeline->getClipPosition(music) == musicPos);
    REQUIRE(f.timeline->checkConsistency());
}

TEST_CASE("TE-50 deleting a bleeped word removes its bleep in the same undo step", "[textedit]")
{
    TextFixture f;
    KdenliveSettings::setTextEditBleepSound(QString());
    f.setTexts({QStringLiteral("a"), QStringLiteral("darn"), QStringLiteral("c")});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.first);
    QString message;
    REQUIRE(session.bleepWords({1}, message) == TextEditResult::Done);
    REQUIRE(session.bleepClips().size() == 1);
    const int undoCount = f.undoStack->count();
    REQUIRE(session.deleteWords({1}, 2, i18n("Delete words"), message) == TextEditResult::Done);
    REQUIRE(f.undoStack->count() == undoCount + 1);
    REQUIRE(session.bleepClips().isEmpty());
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("a"), QStringLiteral("c")}));
    f.undoStack->undo();
    REQUIRE(session.bleepClips().size() == 1);
    REQUIRE(visibleTexts(session) == QStringList({QStringLiteral("a"), QStringLiteral("darn"), QStringLiteral("c")}));
    REQUIRE(session.visibleWords().at(1).bleeped);
}

TEST_CASE("A copy of the clip made with Ctrl+drag is not one of its pieces", "[textedit]")
{
    TextFixture f;
    f.setWords({{10, 20}, {30, 40}, {50, 60}});
    auto av = f.insertAV(100);
    TextEditSession session(f.timeline, av.first);
    REQUIRE(TimelineFunctions::requestItemCopy(f.timeline, av.first, f.tidVideo, 700));
    REQUIRE(session.audioPieces() == QVector<int>({av.second}));
    // A cut still keeps both halves
    REQUIRE(TimelineFunctions::requestClipCut(f.timeline, av.second, 125));
    REQUIRE(session.audioPieces().size() == 2);
}

TEST_CASE("Muting a word split by a cut silences both of its parts", "[textedit]")
{
    TextFixture f;
    f.setTexts({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")});
    auto av = f.insertAV(0);
    TextEditSession session(f.timeline, av.first);
    // "b" plays at 30-40; the cut leaves 3 frames of it in the first piece
    REQUIRE(TimelineFunctions::requestClipCut(f.timeline, av.second, 33));
    QString message;
    REQUIRE(session.muteWords({1}, message) == TextEditResult::Done);
    for (int frame = 30; frame < 40; ++frame) {
        const int piece = pieceAt(session, f.timeline, frame);
        REQUIRE(piece > -1);
        REQUIRE(KdenliveTests::getClipPtr(f.timeline, piece)->clipState() == PlaylistState::Disabled);
    }
    REQUIRE(KdenliveTests::getClipPtr(f.timeline, pieceAt(session, f.timeline, 29))->clipState() != PlaylistState::Disabled);
    REQUIRE(KdenliveTests::getClipPtr(f.timeline, pieceAt(session, f.timeline, 40))->clipState() != PlaylistState::Disabled);
    REQUIRE(f.timeline->checkConsistency());
}
