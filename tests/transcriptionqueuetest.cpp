/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "sequencefixture.hpp"
// test specific headers
#include "timeline2/model/sequencetextsession.hpp"
#include "timeline2/model/texteditsession.hpp"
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

QString untranscribed(SequenceFixture &f)
{
    return KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 200);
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
