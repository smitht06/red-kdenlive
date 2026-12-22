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
#include "timeline2/model/silenceremover.hpp"
#include "timeline2/model/timelinefunctions.hpp"

#include <QElapsedTimer>

namespace {
struct Fixture
{
    std::shared_ptr<ProjectItemModel> binModel;
    std::shared_ptr<DocUndoStack> undoStack;
    std::unique_ptr<KdenliveDoc> document;
    std::shared_ptr<TimelineItemModel> timeline;
    QString binId;
    int tidVideo{-1};

    Fixture()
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
        binId = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), binModel, 100);
        QMap<int, QString> audioInfo;
        audioInfo.insert(1, QStringLiteral("stream1"));
        KdenliveTests::setAudioTargets(timeline, audioInfo);
    }
    ~Fixture() { pCore->projectManager()->closeCurrentDocument(false, false); }

    // Inserts an A/V clip on the video track, returns {video, audio}
    std::pair<int, int> insertAV(int position)
    {
        int video = -1;
        REQUIRE(timeline->requestClipInsertion(binId, tidVideo, position, video));
        int audio = timeline->getClipSplitPartner(video);
        REQUIRE(audio > -1);
        return {video, audio};
    }
};
} // namespace

TEST_CASE("SD-5 video part resolves to its audio partner", "[silence]")
{
    Fixture f;
    auto av = f.insertAV(100);
    const auto units = SilenceRemover::collectUnits(f.timeline, {av.first});
    REQUIRE(units.size() == 1);
    REQUIRE(units.at(0).audioClipId == av.second);
    REQUIRE(units.at(0).memberIds.contains(av.first));
    REQUIRE(units.at(0).memberIds.contains(av.second));
    REQUIRE(units.at(0).skip == SilenceUnit::None);
}

TEST_CASE("SD-29 a selected A/V pair is one unit", "[silence]")
{
    Fixture f;
    auto av = f.insertAV(100);
    const auto units = SilenceRemover::collectUnits(f.timeline, {av.first, av.second});
    REQUIRE(units.size() == 1);
    REQUIRE(units.at(0).memberIds.size() == 2);
}

TEST_CASE("Two separate clips are two units", "[silence]")
{
    Fixture f;
    auto av1 = f.insertAV(100);
    auto av2 = f.insertAV(300);
    const auto units = SilenceRemover::collectUnits(f.timeline, {av1.first, av2.second});
    REQUIRE(units.size() == 2);
}

TEST_CASE("SD-28 partner on a locked track is flagged", "[silence]")
{
    Fixture f;
    auto av = f.insertAV(100);
    f.timeline->setTrackLockedState(f.timeline->getClipTrackId(av.second), true);
    const auto units = SilenceRemover::collectUnits(f.timeline, {av.first});
    REQUIRE(units.size() == 1);
    REQUIRE(units.at(0).skip == SilenceUnit::LockedPartner);
}

TEST_CASE("SD-31 offset partner is flagged", "[silence]")
{
    Fixture f;
    auto av = f.insertAV(100);
    const int audioTrack = f.timeline->getClipTrackId(av.second);
    REQUIRE(f.timeline->requestClipUngroup(av.first));
    REQUIRE(f.timeline->requestClipMove(av.second, audioTrack, 105));
    REQUIRE(f.timeline->requestClipsGroup({av.first, av.second}, true, GroupType::AVSplit) > -1);
    REQUIRE(f.timeline->getClipSplitPartner(av.first) == av.second);
    const auto units = SilenceRemover::collectUnits(f.timeline, {av.first});
    REQUIRE(units.size() == 1);
    REQUIRE(units.at(0).skip == SilenceUnit::OffsetPartner);
}

TEST_CASE("SD-14 time remapped clip is flagged", "[silence]")
{
    Fixture f;
    auto av = f.insertAV(100);
    REQUIRE(f.timeline->requestClipTimeRemap(av.first, true));
    const auto units = SilenceRemover::collectUnits(f.timeline, {av.first});
    REQUIRE(units.size() == 1);
    REQUIRE(units.at(0).skip == SilenceUnit::TimeRemap);
}

TEST_CASE("Video-only clip without partner gives no unit", "[silence]")
{
    Fixture f;
    auto av = f.insertAV(100);
    REQUIRE(f.timeline->requestClipUngroup(av.first));
    REQUIRE(f.timeline->requestItemDeletion(av.second));
    const auto units = SilenceRemover::collectUnits(f.timeline, {av.first});
    REQUIRE(units.isEmpty());
}

TEST_CASE("SD-10 levels come from the bin cache, ignoring effects", "[silence]")
{
    Fixture f;
    auto av = f.insertAV(100);
    auto binClip = f.binModel->getClipByBinID(f.binId);
    const int stream = f.timeline->data(f.timeline->makeClipIndexFromID(av.second), TimelineModel::AudioStreamRole).toInt();
    QVector<int16_t> fake(100 * 5 * 2, 1234);
    auto *copy = new QVector<int16_t>(fake);
    binClip->originalProducer()->set(QStringLiteral("_kdenlive:audio%1").arg(stream).toUtf8().constData(), copy, 0,
                                     [](void *ptr) { delete static_cast<QVector<int16_t> *>(ptr); });
    REQUIRE_FALSE(f.timeline->addClipEffect(av.second, QStringLiteral("volume")).isEmpty());
    REQUIRE(SilenceRemover::levelsForClip(f.timeline, av.second) == fake);
}

TEST_CASE("Source range of a 200% clip is in source frames", "[silence]")
{
    Fixture f;
    auto av = f.insertAV(100);
    REQUIRE(SilenceRemover::sourceRange(f.timeline, av.second) == qMakePair(0, 99));
    Fun undo = []() { return true; };
    Fun redo = []() { return true; };
    REQUIRE(f.timeline->requestClipTimeWarp(av.second, 2., false, true, undo, redo));
    REQUIRE(f.timeline->getClipPlaytime(av.second) == 50);
    REQUIRE(SilenceRemover::sourceRange(f.timeline, av.second) == qMakePair(0, 99));
}

TEST_CASE("SD-30 zone extract can ignore the track active state", "[silence]")
{
    Fixture f;
    auto av1 = f.insertAV(100);
    auto av2 = f.insertAV(300);
    const int audioTrack = f.timeline->getClipTrackId(av1.second);
    f.timeline->setTrackProperty(audioTrack, QStringLiteral("kdenlive:timeline_active"), QStringLiteral("0"));
    // Ungrouped, so only the active state decides whether the audio part follows
    REQUIRE(f.timeline->requestClipUngroup(av2.first));
    Fun undo = []() { return true; };
    Fun redo = []() { return true; };
    REQUIRE(TimelineFunctions::extractZoneWithUndo(f.timeline, {f.tidVideo, audioTrack}, QPoint(120, 130), false, -1, {}, undo, redo, false));
    REQUIRE(f.timeline->getClipPosition(av2.first) == 290);
    REQUIRE(f.timeline->getClipPosition(av2.second) == 290);
}

namespace {
QVector<QVector<FrameSpan>> sameSpans(int unitCount, const QVector<FrameSpan> &spans)
{
    return QVector<QVector<FrameSpan>>(unitCount, spans);
}

int trackPlaytime(const std::shared_ptr<TimelineItemModel> &timeline, int trackId, int from, int to)
{
    int total = 0;
    for (int pos = from; pos < to;) {
        const int cid = timeline->getClipByStartPosition(trackId, pos);
        if (cid > -1) {
            total += timeline->getClipPlaytime(cid);
            pos += timeline->getClipPlaytime(cid);
        } else {
            ++pos;
        }
    }
    return total;
}
} // namespace

TEST_CASE("SD-21 ripple delete keeps A/V together", "[silence]")
{
    Fixture f;
    auto av1 = f.insertAV(100);
    auto av2 = f.insertAV(300);
    const int audioTrack = f.timeline->getClipTrackId(av1.second);
    const auto units = SilenceRemover::collectUnits(f.timeline, {av1.first});
    QStringList skipped;
    REQUIRE(SilenceRemover::apply(f.timeline, units, sameSpans(1, {{20, 70}}), SilenceAction::RippleDelete, skipped));
    REQUIRE(skipped.isEmpty());
    REQUIRE(f.timeline->checkConsistency());
    REQUIRE(trackPlaytime(f.timeline, f.tidVideo, 100, 250) == 50);
    REQUIRE(trackPlaytime(f.timeline, audioTrack, 100, 250) == 50);
    REQUIRE(f.timeline->getClipPosition(av2.first) == 250);
    REQUIRE(f.timeline->getClipPosition(av2.second) == 250);
    // Both remaining pieces are still A/V pairs (Review Focus 3)
    for (int pos : {100, 120}) {
        const int video = f.timeline->getClipByStartPosition(f.tidVideo, pos);
        const int audio = f.timeline->getClipByStartPosition(audioTrack, pos);
        REQUIRE(video > -1);
        REQUIRE(audio > -1);
        REQUIRE(f.timeline->getClipSplitPartner(video) == audio);
    }
}

TEST_CASE("SD-22 other tracks are untouched", "[silence]")
{
    Fixture f;
    auto av1 = f.insertAV(100);
    const int audioTrack = f.timeline->getClipTrackId(av1.second);
    int musicTrack = -1;
    for (int tid : f.timeline->getTracksIds(true)) {
        if (tid != audioTrack) {
            musicTrack = tid;
        }
    }
    REQUIRE(musicTrack > -1);
    int music = -1;
    REQUIRE(f.timeline->requestClipInsertion(f.binId, musicTrack, 150, music, true, true, false));
    if (f.timeline->getClipSplitPartner(music) > -1) {
        const int other = f.timeline->getClipSplitPartner(music);
        REQUIRE(f.timeline->requestClipUngroup(music));
        REQUIRE(f.timeline->requestItemDeletion(other));
    }
    const int musicPos = f.timeline->getClipPosition(music);
    const int musicLength = f.timeline->getClipPlaytime(music);
    QStringList skipped;
    REQUIRE(SilenceRemover::apply(f.timeline, SilenceRemover::collectUnits(f.timeline, {av1.first}), sameSpans(1, {{20, 70}}), SilenceAction::RippleDelete,
                                  skipped));
    REQUIRE(f.timeline->getClipPosition(music) == musicPos);
    REQUIRE(f.timeline->getClipPlaytime(music) == musicLength);
}

TEST_CASE("SD-23 cut leaving gaps moves nothing", "[silence]")
{
    Fixture f;
    auto av1 = f.insertAV(100);
    auto av2 = f.insertAV(300);
    const int audioTrack = f.timeline->getClipTrackId(av1.second);
    QStringList skipped;
    REQUIRE(SilenceRemover::apply(f.timeline, SilenceRemover::collectUnits(f.timeline, {av1.first}), sameSpans(1, {{20, 70}}), SilenceAction::CutLeaveGaps,
                                  skipped));
    REQUIRE(f.timeline->checkConsistency());
    for (int tid : {f.tidVideo, audioTrack}) {
        REQUIRE(f.timeline->getClipByStartPosition(tid, 100) > -1);
        REQUIRE(f.timeline->getClipByStartPosition(tid, 170) > -1);
        REQUIRE(f.timeline->getClipByPosition(tid, 145) == -1);
    }
    REQUIRE(f.timeline->getClipPosition(av2.first) == 300);
    REQUIRE(f.timeline->getClipPosition(av2.second) == 300);
}

TEST_CASE("SD-24 add markers marks the silences only", "[silence]")
{
    Fixture f;
    auto av1 = f.insertAV(100);
    const int markersBefore = f.timeline->getGuideModel()->getAllMarkers().size();
    const int clipMarkersBefore = f.binModel->getClipByBinID(f.binId)->getMarkerModel()->getAllMarkers().size();
    QStringList skipped;
    REQUIRE(SilenceRemover::apply(f.timeline, SilenceRemover::collectUnits(f.timeline, {av1.first}), sameSpans(1, {{10, 20}, {40, 50}, {70, 80}}),
                                  SilenceAction::AddMarkers, skipped));
    const auto markers = f.timeline->getGuideModel()->getAllMarkers();
    REQUIRE(markers.size() == markersBefore + 3);
    const double fps = pCore->getCurrentFps();
    for (int start : {110, 140, 170}) {
        bool found = false;
        for (const auto &m : markers) {
            if (m.time().frames(fps) == start && m.duration().frames(fps) == 10 && m.comment() == QStringLiteral("Silence") && m.hasRange()) {
                found = true;
            }
        }
        REQUIRE(found);
    }
    REQUIRE(f.binModel->getClipByBinID(f.binId)->getMarkerModel()->getAllMarkers().size() == clipMarkersBefore);
    REQUIRE(f.timeline->getClipPosition(av1.first) == 100);
    REQUIRE(f.timeline->getClipPlaytime(av1.first) == 100);
}

TEST_CASE("SD-25 one undo restores every clip", "[silence]")
{
    Fixture f;
    auto av1 = f.insertAV(100);
    auto av2 = f.insertAV(300);
    auto av3 = f.insertAV(500);
    const int clipCount = f.timeline->getClipsCount();
    QStringList skipped;
    REQUIRE(SilenceRemover::apply(f.timeline, SilenceRemover::collectUnits(f.timeline, {av1.first, av2.first, av3.first}), sameSpans(3, {{20, 70}}),
                                  SilenceAction::RippleDelete, skipped));
    REQUIRE(f.timeline->getClipsCount() > clipCount);
    f.undoStack->undo();
    REQUIRE(f.timeline->checkConsistency());
    REQUIRE(f.timeline->getClipsCount() == clipCount);
    REQUIRE(f.timeline->getClipPosition(av1.first) == 100);
    REQUIRE(f.timeline->getClipPosition(av2.first) == 300);
    REQUIRE(f.timeline->getClipPosition(av3.first) == 500);
    REQUIRE(f.timeline->getClipPlaytime(av3.second) == 100);
}

TEST_CASE("Two units on one track are both rippled", "[silence]")
{
    Fixture f;
    auto av1 = f.insertAV(100);
    auto av2 = f.insertAV(300);
    QStringList skipped;
    REQUIRE(SilenceRemover::apply(f.timeline, SilenceRemover::collectUnits(f.timeline, {av1.first, av2.first}), sameSpans(2, {{20, 70}}),
                                  SilenceAction::RippleDelete, skipped));
    REQUIRE(f.timeline->checkConsistency());
    REQUIRE(trackPlaytime(f.timeline, f.tidVideo, 100, 400) == 100);
    // av2 moved 50 frames earlier and lost 50 frames itself
    REQUIRE(f.timeline->getClipByStartPosition(f.tidVideo, 250) > -1);
    REQUIRE(f.timeline->getClipByStartPosition(f.tidVideo, 270) > -1);
}

TEST_CASE("Skipped unit is unchanged and named", "[silence]")
{
    Fixture f;
    auto av1 = f.insertAV(100);
    f.timeline->setTrackLockedState(f.timeline->getClipTrackId(av1.second), true);
    QStringList skipped;
    REQUIRE(SilenceRemover::apply(f.timeline, SilenceRemover::collectUnits(f.timeline, {av1.first}), sameSpans(1, {{20, 70}}), SilenceAction::RippleDelete,
                                  skipped));
    REQUIRE(skipped == QStringList{f.timeline->getClipName(av1.second)});
    REQUIRE_FALSE(skipped.first().isEmpty());
    REQUIRE(f.timeline->getClipPlaytime(av1.first) == 100);
}

TEST_CASE("SD-26 silence next to a mix stops at the mix", "[silence]")
{
    Fixture f;
    // Trim both pieces so the cut at 190 has 10 frames of handles on each side for the mix
    auto av1 = f.insertAV(100);
    REQUIRE(f.timeline->requestItemResize(av1.first, 80, true, true) == 80);
    auto av2 = f.insertAV(180);
    REQUIRE(f.timeline->requestItemResize(av2.first, 90, false, true) == 90);
    REQUIRE(f.timeline->requestItemResize(av1.first, 90, true, true) == 90);
    REQUIRE(f.timeline->getClipPosition(av2.first) == 190);
    REQUIRE(f.timeline->getClipPosition(av2.second) == 190);
    const int audioTrack = f.timeline->getClipTrackId(av1.second);
    REQUIRE(f.timeline->mixClip(av2.first));
    const int mixesVideo = KdenliveTests::getTrackById_const(f.timeline, f.tidVideo)->mixCount();
    const int mixesAudio = KdenliveTests::getTrackById_const(f.timeline, audioTrack)->mixCount();
    REQUIRE(mixesVideo == 1);
    const int mixDuration = f.timeline->getMixDuration(av2.first);
    const int mixStart = f.timeline->getClipPosition(av2.first);
    // A span from 60 frames in to the clip's end reaches into the mix
    const int clipEnd = f.timeline->getClipPlaytime(av1.first);
    QStringList skipped;
    REQUIRE(SilenceRemover::apply(f.timeline, SilenceRemover::collectUnits(f.timeline, {av1.first}), sameSpans(1, {{60, clipEnd}}), SilenceAction::CutLeaveGaps,
                                  skipped));
    REQUIRE(f.timeline->checkConsistency());
    REQUIRE(KdenliveTests::getTrackById_const(f.timeline, f.tidVideo)->mixCount() == mixesVideo);
    REQUIRE(KdenliveTests::getTrackById_const(f.timeline, audioTrack)->mixCount() == mixesAudio);
    REQUIRE(f.timeline->getMixDuration(av2.first) == mixDuration);
    // The gap stops just before the mix, which keeps the frame next to it
    REQUIRE(f.timeline->getClipByPosition(f.tidVideo, mixStart - 2) == -1);
    REQUIRE(f.timeline->getClipByStartPosition(f.tidVideo, mixStart - 1) > -1);
}

TEST_CASE("SD-26 silence after a mix starts past the mix", "[silence]")
{
    Fixture f;
    auto av1 = f.insertAV(100);
    REQUIRE(f.timeline->requestItemResize(av1.first, 80, true, true) == 80);
    auto av2 = f.insertAV(180);
    REQUIRE(f.timeline->requestItemResize(av2.first, 90, false, true) == 90);
    REQUIRE(f.timeline->requestItemResize(av1.first, 90, true, true) == 90);
    REQUIRE(f.timeline->mixClip(av2.first));
    const int audioTrack = f.timeline->getClipTrackId(av2.second);
    const int mixDuration = f.timeline->getMixDuration(av2.first);
    const int mixEnd = f.timeline->getClipPosition(av2.first) + mixDuration;
    const int av2Position = f.timeline->getClipPosition(av2.first);
    // A span from the clip's start to 50 frames in reaches back into the mix
    QStringList skipped;
    REQUIRE(SilenceRemover::apply(f.timeline, SilenceRemover::collectUnits(f.timeline, {av2.first}), sameSpans(1, {{0, 50}}), SilenceAction::CutLeaveGaps,
                                  skipped));
    REQUIRE(f.timeline->checkConsistency());
    REQUIRE(KdenliveTests::getTrackById_const(f.timeline, f.tidVideo)->mixCount() == 1);
    REQUIRE(KdenliveTests::getTrackById_const(f.timeline, audioTrack)->mixCount() == 1);
    REQUIRE(f.timeline->getMixDuration(av2.first) == mixDuration);
    REQUIRE(f.timeline->getClipPosition(av2.first) == av2Position);
    REQUIRE(f.timeline->getClipByPosition(f.tidVideo, av2Position + 49) == -1);
    REQUIRE(f.timeline->getClipByPosition(f.tidVideo, mixEnd - 1) > -1);
}

TEST_CASE("Many silences ripple quickly, report progress and keep A/V pieces paired", "[silence]")
{
    Fixture f;
    // A 3000-frame A/V clip with a 5-frame silence every 10 frames: 300 spans
    f.binId = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 3000);
    auto av = f.insertAV(0);
    QVector<FrameSpan> clipSpans;
    for (int start = 5; start < 3000; start += 10) {
        clipSpans.append({start, start + 5});
    }
    const auto units = SilenceRemover::collectUnits(f.timeline, {av.first});
    QStringList skipped;
    QVector<int> reported;
    QElapsedTimer timer;
    timer.start();
    REQUIRE(SilenceRemover::apply(f.timeline, units, {clipSpans}, SilenceAction::RippleDelete, skipped, [&reported](int done, int total) {
        reported.append(done * 100 / total);
        return true;
    }));
    qWarning() << "300 spans rippled in" << timer.elapsed() << "ms";
    REQUIRE(f.timeline->checkConsistency());
    // 1500 frames removed: the pieces now tile [0, 1500) on both tracks, each audio piece paired with its video piece
    const int audioTrack = f.timeline->getClipTrackId(av.second);
    int position = 0;
    int pieces = 0;
    while (position < 1500) {
        const int audio = f.timeline->getClipByStartPosition(audioTrack, position);
        REQUIRE(audio > -1);
        const int video = f.timeline->getClipSplitPartner(audio);
        REQUIRE(video > -1);
        REQUIRE(f.timeline->getClipPosition(video) == position);
        position += f.timeline->getClipPlaytime(audio);
        ++pieces;
    }
    REQUIRE(position == 1500);
    REQUIRE(pieces == 300);
    REQUIRE(f.timeline->getClipByPosition(audioTrack, 1500) == -1);
    // Progress goes up to 100
    REQUIRE_FALSE(reported.isEmpty());
    REQUIRE(reported.last() == 100);
    REQUIRE(std::is_sorted(reported.cbegin(), reported.cend()));
    // One undo restores the whole clip
    f.undoStack->undo();
    REQUIRE(f.timeline->checkConsistency());
    REQUIRE(f.timeline->getClipPlaytime(av.first) == 3000);
    REQUIRE(f.timeline->getClipPlaytime(av.second) == 3000);
}

TEST_CASE("Cancelling from the progress callback leaves the timeline unchanged", "[silence]")
{
    Fixture f;
    auto av = f.insertAV(100);
    const int undoCount = f.undoStack->count();
    QStringList skipped;
    int calls = 0;
    REQUIRE_FALSE(SilenceRemover::apply(f.timeline, SilenceRemover::collectUnits(f.timeline, {av.first}), {{{10, 20}, {40, 50}, {70, 80}}},
                                        SilenceAction::RippleDelete, skipped, [&calls](int, int) { return ++calls < 2; }));
    REQUIRE(f.timeline->checkConsistency());
    REQUIRE(f.timeline->getClipPosition(av.first) == 100);
    REQUIRE(f.timeline->getClipPlaytime(av.first) == 100);
    REQUIRE(f.timeline->getClipPlaytime(av.second) == 100);
    REQUIRE(f.undoStack->count() == undoCount);
}

TEST_CASE("A clip that ends in silence closes up with the clip after it", "[silence]")
{
    Fixture f;
    auto first = f.insertAV(0);
    auto second = f.insertAV(100);
    const int audioTrack = f.timeline->getClipTrackId(first.second);
    QStringList skipped;
    // Leading, middle and trailing silences: 10 + 10 + 10 frames
    REQUIRE(SilenceRemover::apply(f.timeline, SilenceRemover::collectUnits(f.timeline, {first.first}), {{{0, 10}, {40, 50}, {90, 100}}},
                                  SilenceAction::RippleDelete, skipped));
    REQUIRE(f.timeline->checkConsistency());
    // Pieces [10,40) and [50,90) now tile [0,70)
    const int a1 = f.timeline->getClipByStartPosition(audioTrack, 0);
    REQUIRE(a1 > -1);
    REQUIRE(f.timeline->getClipPlaytime(a1) == 30);
    const int a2 = f.timeline->getClipByStartPosition(audioTrack, 30);
    REQUIRE(a2 > -1);
    REQUIRE(f.timeline->getClipPlaytime(a2) == 40);
    REQUIRE(f.timeline->getClipPosition(f.timeline->getClipSplitPartner(a2)) == 30);
    // The next clip follows straight after, video and audio
    REQUIRE(f.timeline->getClipPosition(second.first) == 70);
    REQUIRE(f.timeline->getClipPosition(second.second) == 70);
}

TEST_CASE("Thousands of silences make one undo step that does not overflow the stack", "[silence]")
{
    Fixture f;
    // The 8-hour video had about 3000 silences: copying the undo step for them overflowed the stack
    f.binId = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 30000);
    auto av = f.insertAV(0);
    QVector<FrameSpan> clipSpans;
    for (int start = 5; start < 30000; start += 10) {
        clipSpans.append({start, start + 5});
    }
    const int undoCount = f.undoStack->count();
    QStringList skipped;
    REQUIRE(SilenceRemover::apply(f.timeline, SilenceRemover::collectUnits(f.timeline, {av.first}), {clipSpans}, SilenceAction::RippleDelete, skipped));
    REQUIRE(f.undoStack->count() == undoCount + 1);
    const int audioTrack = f.timeline->getClipTrackId(av.second);
    REQUIRE(f.timeline->getClipByPosition(audioTrack, 14999) > -1);
    REQUIRE(f.timeline->getClipByPosition(audioTrack, 15000) == -1);
    f.undoStack->undo();
    REQUIRE(f.timeline->checkConsistency());
    REQUIRE(f.timeline->getClipPlaytime(av.first) == 30000);
    f.undoStack->redo();
    REQUIRE(f.timeline->getClipByPosition(audioTrack, 15000) == -1);
}
