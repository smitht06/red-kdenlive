/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "catch.hpp"
#include "test_utils.hpp"
// test specific headers
#include "bin/model/markerlistmodel.hpp"
#include "bin/model/subtitlemodel.hpp"
#include "bin/projectclip.h"
#include "core.h"
#include "doc/docundostack.hpp"
#include "doc/kdenlivedoc.h"
#include "sequencefixture.hpp"
#include "timeline2/model/builders/meltBuilder.hpp"
#include "timeline2/model/sequencetextsession.hpp"
#include "timeline2/model/texteditsession.hpp"
#include "timeline2/model/timelinefunctions.hpp"
#include "timeline2/model/timelineitemmodel.hpp"

#include <KLocalizedString>

namespace {
QStringList g_messages;
void captureMessage(QtMsgType, const QMessageLogContext &, const QString &message)
{
    g_messages << message;
}

// A bin clip of @p length frames; with @p spoken, a word "w<i>" every 25 frames from frame 25, 10 frames long
QString recording(SequenceFixture &f, int length, bool spoken = true)
{
    const QString binId = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, length);
    if (spoken) {
        Transcript t;
        t.engine = SpeechEngine::Vosk;
        QVector<TranscriptWord> words;
        for (int frame = 25; frame + 10 < length; frame += 25) {
            TranscriptWord w;
            w.text = QStringLiteral("w%1").arg(words.size());
            w.start = frame / f.fps;
            w.end = (frame + 10) / f.fps;
            w.sentenceStart = words.isEmpty();
            words << w;
        }
        t.merge(words, qMakePair(0, length - 1), f.fps);
        t.save(f.binModel->getClipByBinID(binId));
    }
    return binId;
}

// Cuts the clip at @p clip into pieces of @p step frames; with @p dropEveryOther, deletes the 2nd, 4th… piece (source gaps, as Remove Silence leaves)
void cutIntoPieces(SequenceFixture &f, int clip, int step, bool dropEveryOther)
{
    const int track = f.timeline->getClipTrackId(clip);
    const int start = f.timeline->getClipPosition(clip);
    const int end = start + f.timeline->getClipPlaytime(clip);
    for (int pos = end - step; pos > start; pos -= step) {
        REQUIRE(TimelineFunctions::requestClipCut(f.timeline, f.timeline->getClipByPosition(track, pos), pos));
    }
    if (dropEveryOther) {
        for (int pos = start + step; pos < end; pos += 2 * step) {
            REQUIRE(f.timeline->requestItemDeletion(f.timeline->getClipByPosition(track, pos)));
        }
    }
}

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

namespace {
QVector<int> guideFrames(const std::shared_ptr<TimelineItemModel> &timeline, double fps)
{
    QVector<int> frames;
    for (const auto &g : timeline->getGuideModel()->getAllMarkers()) {
        frames << g.time().frames(fps);
    }
    std::sort(frames.begin(), frames.end());
    return frames;
}

// A speech clip on A1 saying "keep" at 100-110, "cut" at 250-262 (10.0-10.48 s) and "end" at 400-410
int speechClip(SequenceFixture &f, int position = 0)
{
    const QString bin = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    f.setWords(bin, {QStringLiteral("keep"), QStringLiteral("cut"), QStringLiteral("end")}, {{100, 110}, {250, 262}, {400, 410}});
    return f.insertAudio(bin, f.audioTracks.at(0), position);
}

int deleteCut(SequenceTextSession &s, int margin = 0)
{
    const auto words = s.visibleWords();
    for (int i = 0; i < words.size(); ++i) {
        if (s.wordOf(words.at(i)).text == QLatin1String("cut")) {
            QString message;
            return int(s.deleteWords({i}, margin, i18n("Delete words"), message));
        }
    }
    return -1;
}
} // namespace

TEST_CASE("SQ-15 SQ-16 a deleted word is cut out of every track, and one undo restores it", "[sequencetext]")
{
    SequenceFixture f;
    speechClip(f);
    const QString musicBin = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    const int music = f.insertAudio(musicBin, f.audioTracks.at(1), 0);
    const QString color = KdenliveTests::createProducer(pCore->getProjectProfile(), "red", f.binModel, 500);
    const int v2 = videoTracks(f.timeline).last();
    int title = -1;
    REQUIRE(f.timeline->requestClipInsertion(color, v2, 200, title));
    REQUIRE(f.timeline->requestItemResize(title, 100, true, true) == 100);
    int later = -1;
    REQUIRE(f.timeline->requestClipInsertion(color, v2, 450, later));
    SequenceTextSession s(f.timeline);
    // Cut runs from "keep"'s end (110) to "end"'s start (400) with margin 0
    REQUIRE(deleteCut(s) == int(TextEditResult::Done));
    int musicLeft = 0;
    for (int id : f.timeline->getItemsInRange(f.audioTracks.at(1), 0, -1, false)) {
        musicLeft += f.timeline->getClipPlaytime(id);
    }
    CHECK(musicLeft == 500 - 290);
    CHECK(f.timeline->getClipPosition(later) == 450 - 290);
    CHECK(f.timeline->getClipByPosition(v2, 150) == -1);
    QStringList words;
    for (const auto &w : s.visibleWords()) {
        words << s.wordOf(w).text;
    }
    CHECK(words == QStringList({QStringLiteral("keep"), QStringLiteral("end")}));
    // SQ-16
    f.undoStack->undo();
    CHECK(f.timeline->getClipPosition(later) == 450);
    CHECK(f.timeline->getClipPosition(title) == 200);
    CHECK(f.timeline->getClipPlaytime(music) == 500);
    words.clear();
    for (const auto &w : s.visibleWords()) {
        words << s.wordOf(w).text;
    }
    CHECK(words == QStringList({QStringLiteral("keep"), QStringLiteral("cut"), QStringLiteral("end")}));
}

TEST_CASE("SQ-17 an overlapping word on another speech track goes with the cut", "[sequencetext]")
{
    SequenceFixture f;
    speechClip(f);
    const QString other = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    f.setWords(other, {QStringLiteral("overlap")}, {{255, 260}});
    f.insertAudio(other, f.audioTracks.at(1), 0);
    SequenceTextSession s(f.timeline);
    REQUIRE(deleteCut(s) == int(TextEditResult::Done));
    for (const auto &w : s.visibleWords()) {
        CHECK(s.wordOf(w).text != QLatin1String("overlap"));
    }
}

TEST_CASE("SQ-18 a refused cut changes nothing and names the track", "[sequencetext]")
{
    SequenceFixture f;
    const int speech = speechClip(f);
    const QString color = KdenliveTests::createProducer(pCore->getProjectProfile(), "red", f.binModel, 500);
    const int v2 = videoTracks(f.timeline).last();
    int title = -1;
    REQUIRE(f.timeline->requestClipInsertion(color, v2, 0, title));
    f.timeline->setTrackLockedState(v2, true);
    SequenceTextSession s(f.timeline);
    const auto words = s.visibleWords();
    QString message;
    CHECK(s.deleteWords({1}, 0, i18n("Delete words"), message) == TextEditResult::Refused);
    CHECK(message.contains(f.timeline->getTrackFullName(v2)));
    CHECK(f.timeline->getClipPlaytime(speech) == 500);
    CHECK(s.visibleWords().size() == words.size());
}

TEST_CASE("SQ-20 SQ-21 guides after a cut move with it, guides inside are removed until undo", "[sequencetext]")
{
    SequenceFixture f;
    speechClip(f, 0);
    // The cut runs 110-400 (290 frames)
    f.timeline->getGuideModel()->addMarker(GenTime(50, f.fps), QStringLiteral("before"));
    f.timeline->getGuideModel()->addMarker(GenTime(200, f.fps), QStringLiteral("inside"));
    f.timeline->getGuideModel()->addMarker(GenTime(450, f.fps), QStringLiteral("after"));
    SequenceTextSession s(f.timeline);
    REQUIRE(deleteCut(s) == int(TextEditResult::Done));
    CHECK(guideFrames(f.timeline, f.fps) == QVector<int>({50, 160}));
    f.undoStack->undo();
    CHECK(guideFrames(f.timeline, f.fps) == QVector<int>({50, 200, 450}));
}

TEST_CASE("SQ-22 subtitles across a cut edge are shortened, later ones move whole", "[sequencetext]")
{
    SequenceFixture f;
    speechClip(f, 0);
    auto subtitles = f.timeline->createSubtitleModel();
    subtitles->removeAllSubtitles();
    const int across = KdenliveTests::getNextId();
    const int atEnd = KdenliveTests::getNextId();
    const int inside = KdenliveTests::getNextId();
    REQUIRE(subtitles->addSubtitle(across, {0, GenTime(60, f.fps)},
                                   SubtitleEvent(true, GenTime(160, f.fps), "Default", "", 0, 0, 0, "", QStringLiteral("across")), false, false));
    REQUIRE(subtitles->addSubtitle(inside, {0, GenTime(200, f.fps)},
                                   SubtitleEvent(true, GenTime(240, f.fps), "Default", "", 0, 0, 0, "", QStringLiteral("inside")), false, false));
    REQUIRE(subtitles->addSubtitle(atEnd, {0, GenTime(400, f.fps)},
                                   SubtitleEvent(true, GenTime(420, f.fps), "Default", "", 0, 0, 0, "", QStringLiteral("at end")), false, false));
    SequenceTextSession s(f.timeline);
    REQUIRE(deleteCut(s) == int(TextEditResult::Done));
    // The cut is 110-400
    CHECK(f.timeline->getItemPosition(across) == 60);
    CHECK(f.timeline->getItemPlaytime(across) == 50);
    CHECK(subtitles->rowCount() == 2);
    CHECK(f.timeline->getItemPosition(atEnd) == 110);
    CHECK(f.timeline->getItemPlaytime(atEnd) == 20);
    f.undoStack->undo();
    CHECK(subtitles->rowCount() == 3);
}

TEST_CASE("SQ-23 clip markers stay on their clips", "[sequencetext]")
{
    SequenceFixture f;
    speechClip(f, 0);
    const QString laterBin = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 100);
    f.binModel->getClipByBinID(laterBin)->getMarkerModel()->addMarker(GenTime(25, f.fps), QStringLiteral("one second in"));
    const int later = f.insertAudio(laterBin, f.audioTracks.at(1), 600);
    SequenceTextSession s(f.timeline);
    s.setSpeechTrack(f.audioTracks.at(1), false);
    REQUIRE(deleteCut(s) == int(TextEditResult::Done));
    CHECK(f.timeline->getClipPosition(later) == 310);
    const auto markers = f.binModel->getClipByBinID(laterBin)->getMarkerModel()->getAllMarkers();
    REQUIRE(markers.size() == 1);
    CHECK(markers.first().time().frames(f.fps) == 25);
}

TEST_CASE("Hundreds of cuts in one undo entry", "[sequencetext]")
{
    SequenceFixture f;
    const QString bin = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 3000);
    QStringList texts;
    QVector<QPair<int, int>> frames;
    for (int i = 0; i < 600; ++i) {
        texts << (i % 2 ? QStringLiteral("gone") : QStringLiteral("kept"));
        frames << qMakePair(5 * i, 5 * i + 2);
    }
    f.setWords(bin, texts, frames);
    const int clip = f.insertAudio(bin, f.audioTracks.at(0), 0);
    SequenceTextSession s(f.timeline);
    QVector<int> odd;
    for (int i = 1; i < 600; i += 2) {
        odd << i;
    }
    QString message;
    REQUIRE(s.deleteWords(odd, 0, i18n("Delete words"), message) == TextEditResult::Done);
    CHECK(s.visibleWords().size() == 300);
    f.undoStack->undo();
    CHECK(s.visibleWords().size() == 600);
    CHECK(f.timeline->getClipPlaytime(clip) == 3000);
}

namespace {
QStringList allTexts(SequenceTextSession &s)
{
    QStringList result;
    for (const auto &v : s.visibleWords()) {
        result << s.wordOf(v).text;
    }
    return result;
}

int indexOf(SequenceTextSession &s, const QString &text)
{
    const auto words = s.visibleWords();
    for (int i = 0; i < words.size(); ++i) {
        if (s.wordOf(words.at(i)).text == text) {
            return i;
        }
    }
    return -1;
}
} // namespace

TEST_CASE("SQ-25 delete all matches cuts them in every clip as one undo entry", "[sequencetext]")
{
    SequenceFixture f;
    for (int i = 0; i < 3; ++i) {
        f.insertAudio(f.clipSaying({QStringLiteral("hello"), QStringLiteral("there")}), f.audioTracks.at(0), 600 * i);
    }
    SequenceTextSession s(f.timeline);
    QString message;
    REQUIRE(s.deleteMatches(QStringLiteral("hello"), 0, message) == TextEditResult::Done);
    CHECK_FALSE(allTexts(s).contains(QStringLiteral("hello")));
    CHECK(allTexts(s).count(QStringLiteral("there")) == 3);
    f.undoStack->undo();
    CHECK(allTexts(s).count(QStringLiteral("hello")) == 3);
}

TEST_CASE("SQ-26 remove filler words works across clips as one undo entry", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("so"), QStringLiteral("um"), QStringLiteral("yes")}), f.audioTracks.at(0), 0);
    f.insertAudio(f.clipSaying({QStringLiteral("uh"), QStringLiteral("no")}), f.audioTracks.at(0), 600);
    SequenceTextSession s(f.timeline);
    QString message;
    REQUIRE(s.removeFillers(0, message) == TextEditResult::Done);
    CHECK(allTexts(s) == QStringList({QStringLiteral("so"), QStringLiteral("yes"), QStringLiteral("no")}));
    f.undoStack->undo();
    CHECK(allTexts(s).size() == 5);
}

TEST_CASE("SQ-27 muting silences only the speaker's clip", "[sequencetext]")
{
    SequenceFixture f;
    const int speech = f.insertAudio(f.clipSaying({QStringLiteral("a"), QStringLiteral("darn"), QStringLiteral("b")}), f.audioTracks.at(0), 0);
    const QString musicBin = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    const int music = f.insertAudio(musicBin, f.audioTracks.at(1), 0);
    SequenceTextSession s(f.timeline);
    s.setSpeechTrack(f.audioTracks.at(1), false);
    QString message;
    REQUIRE(s.muteWords({indexOf(s, QStringLiteral("darn"))}, message) == TextEditResult::Done);
    const auto words = s.visibleWords();
    CHECK(words.at(indexOf(s, QStringLiteral("darn"))).muted);
    CHECK_FALSE(words.at(indexOf(s, QStringLiteral("a"))).muted);
    CHECK(f.timeline->getClipPosition(music) == 0);
    CHECK(f.timeline->getClipPlaytime(music) == 500);
    int speechTotal = 0;
    for (int id : f.timeline->getItemsInRange(f.audioTracks.at(0), 0, -1, false)) {
        speechTotal += f.timeline->getClipPlaytime(id);
    }
    CHECK(speechTotal == 500);
    CHECK(f.timeline->getClipPosition(speech) == 0);
}

TEST_CASE("SQ-28 bleeping silences the speaker and puts a bleep under the word", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("a"), QStringLiteral("darn"), QStringLiteral("b")}), f.audioTracks.at(0), 0);
    const QString musicBin = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    const int music = f.insertAudio(musicBin, f.audioTracks.at(1), 0);
    SequenceTextSession s(f.timeline);
    s.setSpeechTrack(f.audioTracks.at(1), false);
    QString message;
    REQUIRE(s.bleepWords({indexOf(s, QStringLiteral("darn"))}, message) == TextEditResult::Done);
    CHECK(s.visibleWords().at(indexOf(s, QStringLiteral("darn"))).bleeped);
    REQUIRE(s.clipSessions().size() == 1);
    CHECK(s.clipSessions().first()->bleepClips().size() == 1);
    CHECK(f.timeline->getItemsInRange(f.audioTracks.at(1), 0, -1, false).size() == 1);
    CHECK(f.timeline->getClipPlaytime(music) == 500);
    f.undoStack->undo();
    CHECK(s.clipSessions().first()->bleepClips().isEmpty());
}

TEST_CASE("SQ-29 remove silence cuts only where no speech track has a word", "[sequencetext]")
{
    SequenceFixture f;
    const QString aBin = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    {
        Transcript t;
        t.engine = SpeechEngine::Vosk;
        TranscriptWord w1{QStringLiteral("a"), 25 / f.fps, 35 / f.fps, true};
        TranscriptWord w2{QStringLiteral("b"), 200 / f.fps, 210 / f.fps, true};
        t.merge({w1, w2}, qMakePair(0, 499), f.fps);
        t.save(f.binModel->getClipByBinID(aBin));
    }
    const QString xBin = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    f.setWords(xBin, {QStringLiteral("x")}, {{100, 110}});
    f.insertAudio(aBin, f.audioTracks.at(0), 0, 300);
    f.insertAudio(xBin, f.audioTracks.at(1), 0, 300);
    SequenceTextSession s(f.timeline);
    QString message;
    REQUIRE(s.removeNoSpeech(0, message) == TextEditResult::Done);
    CHECK(allTexts(s) == QStringList({QStringLiteral("a"), QStringLiteral("x"), QStringLiteral("b")}));
    int total = 0;
    for (int id : f.timeline->getItemsInRange(f.audioTracks.at(0), 0, -1, false)) {
        total += f.timeline->getClipPlaytime(id);
    }
    // Kept: a 25-35, x 100-110, b 200-210
    CHECK(total == 30);
}

TEST_CASE("SQ-6 the ticks survive reloading the sequence", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("one")}), f.audioTracks.at(0), 0);
    f.insertAudio(f.clipSaying({QStringLiteral("two")}), f.audioTracks.at(1), 0);
    {
        SequenceTextSession s(f.timeline);
        s.setSpeechTrack(f.audioTracks.at(1), false);
    }
    auto reloaded = TimelineItemModel::construct(QUuid::createUuid(), f.undoStack);
    REQUIRE(constructTimelineFromTractor(reloaded, nullptr, *f.timeline->tractor(), QString()));
    const QString property = QString::fromUtf8(SequenceTextSession::speechProperty);
    QMap<int, QString> ticks;
    for (int tid : reloaded->getTracksIds(true)) {
        ticks.insert(reloaded->getTrackPosition(tid), reloaded->getTrackProperty(tid, property).toString());
    }
    CHECK(ticks.value(f.timeline->getTrackPosition(f.audioTracks.at(0))) == QLatin1String("1"));
    CHECK(ticks.value(f.timeline->getTrackPosition(f.audioTracks.at(1))) == QLatin1String("0"));
    reloaded.reset();
}

TEST_CASE("SQ-7 a clip without words that starts before another clip's first word comes before that clip", "[sequencetext]")
{
    SequenceFixture f;
    // First word at 25
    f.insertAudio(f.clipSaying({QStringLiteral("hello")}), f.audioTracks.at(0), 0);
    const QString music = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    f.insertAudio(music, f.audioTracks.at(1), 10);
    SequenceTextSession s(f.timeline);
    const auto dividers = s.dividers();
    REQUIRE(dividers.size() == 2);
    CHECK(dividers.at(0).firstWord == -1);
    CHECK(dividers.at(0).frame == 10);
    CHECK(dividers.at(1).firstWord == 0);
}

TEST_CASE("Deleting the last words of the sequence shows no error", "[sequencetext]")
{
    SequenceFixture f;
    const int clip = f.insertAudio(f.clipSaying({QStringLiteral("hello"), QStringLiteral("world")}), f.audioTracks.at(0), 0, 200);
    SequenceTextSession s(f.timeline);
    QString message;
    g_messages.clear();
    QtMessageHandler previous = qInstallMessageHandler(captureMessage);
    const auto result = s.deleteWords({1}, 2, i18n("Delete words"), message);
    qInstallMessageHandler(previous);
    REQUIRE(result == TextEditResult::Done);
    CHECK(f.timeline->getClipPlaytime(clip) == 37);
    CHECK_FALSE(g_messages.join(QLatin1Char('\n')).contains(i18n("No clip selected")));
}

TEST_CASE("SQ-33 pieces of one recording read as one clip", "[sequencetext]")
{
    SequenceFixture f;
    const QString spoken = recording(f, 1000);
    cutIntoPieces(f, f.insertAudio(spoken, f.audioTracks.at(0), 0, 1000), 50, true);
    // An untranscribed recording cut into touching pieces
    const QString silent = recording(f, 1000, false);
    cutIntoPieces(f, f.insertAudio(silent, f.audioTracks.at(1), 0, 1000), 50, false);
    SequenceTextSession s(f.timeline);
    CHECK(s.clipSessions().size() == 2);
    // One name line per recording: the untranscribed one (frame 0) before the spoken one's first word (frame 25)
    const auto dividers = s.dividers();
    REQUIRE(dividers.size() == 2);
    CHECK(dividers.at(0).binId == silent);
    CHECK(dividers.at(1).binId == spoken);
    CHECK(s.untranscribedSpans() == QVector<QPair<int, int>>{{0, 1000}});
    // Words every 25 frames; the first kept piece holds 1 word, the other nine 2 each
    CHECK(texts(s).size() == 19);
}

TEST_CASE("SQ-34 a recording that comes back after another clip gets a divider again", "[sequencetext]")
{
    SequenceFixture f;
    const QString a = recording(f, 500);
    const QString b = f.clipSaying({QStringLiteral("bee")});
    const int track = f.audioTracks.at(0);
    cutIntoPieces(f, f.insertAudio(a, track, 0, 200), 100, false);
    f.insertAudio(b, track, 200, 100);
    // A again, from source frame 250 on
    const int again = f.insertAudio(a, track, 400, 500);
    REQUIRE(TimelineFunctions::requestClipCut(f.timeline, again, 650));
    REQUIRE(f.timeline->requestItemDeletion(again));
    SequenceTextSession s(f.timeline);
    QStringList order;
    for (const auto &d : s.dividers()) {
        order << d.binId;
    }
    CHECK(order == QStringList({a, b, a}));
}

TEST_CASE("A piece that repeats earlier footage of the same recording stays its own clip", "[sequencetext]")
{
    SequenceFixture f;
    const QString a = recording(f, 200);
    f.insertAudio(a, f.audioTracks.at(0), 0, 200);
    f.insertAudio(a, f.audioTracks.at(0), 200, 200);
    SequenceTextSession s(f.timeline);
    CHECK(s.clipSessions().size() == 2);
    CHECK(texts(s).size() == 14);
    // Same file twice in a row: one name line
    CHECK(s.dividers().size() == 1);
}
