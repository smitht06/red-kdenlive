/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "sequencefixture.hpp"
// test specific headers
#include "timeline2/model/sequencetextsession.hpp"
#include "timeline2/model/texteditsession.hpp"
#include "timeline2/model/timelinefunctions.hpp"
#include "timeline2/model/transcriptionqueue.hpp"

#include <KLocalizedString>

namespace {
// Pretends the queue's current item was transcribed: its clip says "done" at the start of the range
void finishCurrent(SequenceTextSession &s, TranscriptionQueue &queue, double fps)
{
    const auto item = queue.current();
    REQUIRE(item.has_value());
    TextEditSession *clip = s.clipSession(item->tag);
    REQUIRE(clip);
    TranscriptWord w;
    w.text = QStringLiteral("done");
    w.start = (item->range.first + 5) / fps;
    w.end = (item->range.first + 15) / fps;
    w.sentenceStart = true;
    clip->transcript().merge({w}, item->range, fps);
    clip->transcript().save(clip->binClip());
    queue.finished();
    s.sync();
}

QString untranscribed(SequenceFixture &f, int length = 200)
{
    return KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, length);
}

// Puts the source ranges @p keep (end exclusive) of a new untranscribed file of @p length frames on A1, as pieces of one clip
QString piecesOf(SequenceFixture &f, int length, const QVector<QPair<int, int>> &keep)
{
    const QString bin = untranscribed(f, length);
    const int track = f.audioTracks.at(0);
    f.insertAudio(bin, track, 0, length);
    QVector<int> starts{0};
    for (const auto &k : keep) {
        starts << k.first << k.second;
    }
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    starts.erase(std::remove_if(starts.begin(), starts.end(), [length](int frame) { return frame >= length; }), starts.end());
    for (int i = starts.size() - 1; i > 0; --i) {
        REQUIRE(TimelineFunctions::requestClipCut(f.timeline, f.timeline->getClipByPosition(track, starts.at(i)), starts.at(i)));
    }
    // Without ripple, deleting a piece leaves the others where they are
    for (int start : std::as_const(starts)) {
        const bool kept = std::any_of(keep.cbegin(), keep.cend(), [start](const QPair<int, int> &k) { return k.first == start; });
        if (!kept) {
            REQUIRE(f.timeline->requestItemDeletion(f.timeline->getClipByPosition(track, start)));
        }
    }
    return bin;
}
} // namespace

TEST_CASE("SQ-12 the clips never transcribed are queued in timeline order", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("known")}), f.audioTracks.at(0), 0);
    const int second = f.insertAudio(untranscribed(f), f.audioTracks.at(0), 900);
    const int first = f.insertAudio(untranscribed(f), f.audioTracks.at(0), 600);
    SequenceTextSession s(f.timeline);
    TranscriptionQueue queue;
    queue.rebuild(&s);
    REQUIRE_FALSE(queue.isEmpty());
    CHECK(queue.size() == 2);
    const QString firstTag = s.clipSessions().at(1)->groupTag();
    CHECK(queue.current()->tag == firstTag);
    CHECK(f.timeline->getClipPosition(first) < f.timeline->getClipPosition(second));
    CHECK(queue.progressText() == i18n("Transcribing clip %1 of %2…", 1, 2));
    finishCurrent(s, queue, f.fps);
    CHECK(queue.progressText() == i18n("Transcribing clip %1 of %2…", 2, 2));
}

TEST_CASE("SQ-13 SQ-30 Stop keeps finished clips and a later queue resumes", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(untranscribed(f), f.audioTracks.at(0), 0);
    f.insertAudio(untranscribed(f), f.audioTracks.at(0), 600);
    SequenceTextSession s(f.timeline);
    TranscriptionQueue queue;
    queue.rebuild(&s);
    REQUIRE(queue.size() == 2);
    finishCurrent(s, queue, f.fps);
    queue.stop();
    CHECK(queue.isEmpty());
    QStringList words;
    for (const auto &w : s.visibleWords()) {
        words << s.wordOf(w).text;
    }
    CHECK(words == QStringList{QStringLiteral("done")});
    CHECK(s.clipSessions().at(0)->sourceMissingRanges().isEmpty());
    CHECK_FALSE(s.clipSessions().at(1)->sourceMissingRanges().isEmpty());
    // SQ-30
    TranscriptionQueue later;
    later.rebuild(&s);
    CHECK(later.size() == 1);
    CHECK(later.current()->tag == s.clipSessions().at(1)->groupTag());
}

TEST_CASE("SQ-14 a clip added while open is queued once", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(untranscribed(f), f.audioTracks.at(0), 0);
    SequenceTextSession s(f.timeline);
    TranscriptionQueue queue;
    queue.rebuild(&s);
    REQUIRE(queue.size() == 1);
    f.insertAudio(untranscribed(f), f.audioTracks.at(1), 300);
    s.sync();
    queue.rebuild(&s);
    CHECK(queue.size() == 2);
    queue.rebuild(&s);
    CHECK(queue.size() == 2);
}

TEST_CASE("Two instances of one bin clip are transcribed once", "[sequencetext]")
{
    SequenceFixture f;
    const QString bin = untranscribed(f);
    f.insertAudio(bin, f.audioTracks.at(0), 0);
    f.insertAudio(bin, f.audioTracks.at(0), 600);
    SequenceTextSession s(f.timeline);
    REQUIRE(s.clipSessions().size() == 2);
    TranscriptionQueue queue;
    queue.rebuild(&s);
    CHECK(queue.size() == 1);
}

TEST_CASE("A queue rebuilt for another timeline drops the old items", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(untranscribed(f), f.audioTracks.at(0), 0);
    SequenceTextSession s(f.timeline);
    TranscriptionQueue queue;
    queue.rebuild(&s);
    REQUIRE(queue.size() == 1);
    auto other = KdenliveTests::createTimelineModel(QUuid::createUuid(), f.undoStack);
    SequenceTextSession elsewhere(other);
    queue.rebuild(&elsewhere);
    CHECK(queue.isEmpty());
}

TEST_CASE("SQ-35 pieces of a file less than 30 s apart are transcribed in one run", "[sequencetext]")
{
    SequenceFixture f;
    const int gap = int(10 * f.fps);
    const QString bin = piecesOf(f, 3000, {{0, 100}, {100 + gap, 200 + gap}, {200 + 2 * gap, 300 + 2 * gap}});
    SequenceTextSession s(f.timeline);
    REQUIRE(f.timeline->getTrackClipsCount(f.audioTracks.at(0)) == 3);
    TranscriptionQueue queue;
    queue.rebuild(&s);
    REQUIRE(queue.size() == 1);
    CHECK(queue.current()->binId == bin);
    CHECK(queue.current()->range == qMakePair(0, 299 + 2 * gap));
}

TEST_CASE("SQ-36 pieces of a file more than 30 s apart are transcribed apart", "[sequencetext]")
{
    SequenceFixture f;
    const int gap = int(60 * f.fps);
    piecesOf(f, 3000 + gap, {{0, 100}, {100 + gap, 200 + gap}});
    SequenceTextSession s(f.timeline);
    REQUIRE(f.timeline->getTrackClipsCount(f.audioTracks.at(0)) == 2);
    TranscriptionQueue queue;
    queue.rebuild(&s);
    REQUIRE(queue.size() == 2);
    CHECK(queue.current()->range == qMakePair(0, 99));
    finishCurrent(s, queue, f.fps);
    REQUIRE(queue.size() == 1);
    CHECK(queue.current()->range == qMakePair(100 + gap, 199 + gap));
}

TEST_CASE("A long untranscribed clip is transcribed in runs of at most 10 minutes, with the part shown", "[sequencetext]")
{
    SequenceFixture f;
    const int tenMinutes = int(std::lround(600 * f.fps));
    const int length = int(std::lround(1500 * f.fps));
    f.insertAudio(untranscribed(f, length), f.audioTracks.at(0), 0, length);
    SequenceTextSession s(f.timeline);
    TranscriptionQueue queue;
    queue.rebuild(&s);
    REQUIRE(queue.size() == 3);
    CHECK(queue.current()->range == qMakePair(0, tenMinutes - 1));
    CHECK(queue.progressText() == i18n("Transcribing clip %1 of %2, part %3 of %4…", 1, 1, 1, 3));
    finishCurrent(s, queue, f.fps);
    queue.rebuild(&s);
    REQUIRE(queue.size() == 2);
    CHECK(queue.current()->range == qMakePair(tenMinutes, 2 * tenMinutes - 1));
    CHECK(queue.progressText() == i18n("Transcribing clip %1 of %2, part %3 of %4…", 1, 1, 2, 3));
}
