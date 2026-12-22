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
#include "timeline2/model/transcript.hpp"

namespace {
TranscriptWord word(const QString &text, double start, double end, bool sentenceStart = false)
{
    TranscriptWord w;
    w.text = text;
    w.start = start;
    w.end = end;
    w.sentenceStart = sentenceStart;
    return w;
}

QStringList texts(const Transcript &t)
{
    QStringList result;
    for (const auto &w : t.words) {
        result << w.text;
    }
    return result;
}
} // namespace

TEST_CASE("TE-9 a fresh transcript misses the whole used range", "[textedit]")
{
    Transcript t;
    const auto missing = t.missingRanges(250, 499);
    REQUIRE(missing.size() == 1);
    REQUIRE(missing.at(0) == qMakePair(250, 499));
}

TEST_CASE("TE-11 an extended clip misses only the new part", "[textedit]")
{
    Transcript t;
    t.merge({word(QStringLiteral("hello"), 11., 11.4, true)}, qMakePair(250, 499), 25.);
    const auto missing = t.missingRanges(250, 624);
    REQUIRE(missing.size() == 1);
    REQUIRE(missing.at(0) == qMakePair(500, 624));
    REQUIRE(t.missingRanges(250, 499).isEmpty());
    // A range starting before the covered one misses both ends
    const auto both = t.missingRanges(200, 520);
    REQUIRE(both.size() == 2);
    REQUIRE(both.at(0) == qMakePair(200, 249));
    REQUIRE(both.at(1) == qMakePair(500, 520));
}

TEST_CASE("Merging touching ranges keeps words sorted without duplicates", "[textedit]")
{
    Transcript t;
    t.merge({word(QStringLiteral("one"), 11., 11.4, true), word(QStringLiteral("two"), 19.5, 19.9)}, qMakePair(250, 499), 25.);
    t.merge({word(QStringLiteral("three"), 20.1, 20.5, true), word(QStringLiteral("four"), 24., 24.5)}, qMakePair(500, 624), 25.);
    REQUIRE(texts(t) == QStringList({QStringLiteral("one"), QStringLiteral("two"), QStringLiteral("three"), QStringLiteral("four")}));
    REQUIRE(t.covered.size() == 1);
    REQUIRE(t.covered.at(0) == qMakePair(250, 624));
    // Transcribing a range again replaces its words instead of adding them twice
    t.merge({word(QStringLiteral("TWO"), 19.5, 19.9, true)}, qMakePair(475, 499), 25.);
    REQUIRE(texts(t) == QStringList({QStringLiteral("one"), QStringLiteral("TWO"), QStringLiteral("three"), QStringLiteral("four")}));
    REQUIRE(t.covered.size() == 1);
}

TEST_CASE("TE-10 TE-12 the transcript round-trips through JSON and the bin clip, apart from kdenlive:speech", "[textedit]")
{
    Transcript t;
    t.engine = SpeechEngine::Vosk;
    t.merge({word(QStringLiteral("Hello,"), 11., 11.4, true), word(QStringLiteral("world"), 11.5, 12.)}, qMakePair(250, 499), 25.);
    const Transcript back = Transcript::fromJson(t.toJson());
    REQUIRE(back.engine == SpeechEngine::Vosk);
    REQUIRE(texts(back) == texts(t));
    REQUIRE(back.words.at(0).sentenceStart);
    REQUIRE_FALSE(back.words.at(1).sentenceStart);
    REQUIRE(back.words.at(1).start == Approx(11.5));
    REQUIRE(back.words.at(1).end == Approx(12.));
    REQUIRE(back.covered == t.covered);
    REQUIRE(Transcript::property == QStringLiteral("kdenlive:timelinetranscript"));

    auto binModel = pCore->projectItemModel();
    binModel->clean();
    auto undoStack = std::make_shared<DocUndoStack>(nullptr);
    std::unique_ptr<KdenliveDoc> document(new KdenliveDoc(undoStack, {2, 2}));
    pCore->projectManager()->testSetDocument(document.get());
    QDateTime documentDate = QDateTime::currentDateTime();
    KdenliveTests::updateTimeline(false, QString(), QString(), documentDate, 0);
    pCore->projectManager()->testSetActiveTimeline(document->getTimeline(document->uuid()));
    const QString binId = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), binModel, 100);
    auto clip = binModel->getClipByBinID(binId);
    REQUIRE(clip);
    REQUIRE(Transcript::load(clip).words.isEmpty());
    clip->setProducerProperty(QStringLiteral("kdenlive:speech"), QStringLiteral("<p>bin mode</p>"));
    const int undoCount = undoStack->count();
    t.save(clip);
    REQUIRE(undoStack->count() == undoCount);
    const Transcript loaded = Transcript::load(clip);
    REQUIRE(texts(loaded) == texts(t));

    // TE-12 bin-mode transcript and timeline transcript are kept apart
    REQUIRE(clip->getProducerProperty(QStringLiteral("kdenlive:speech")) == QStringLiteral("<p>bin mode</p>"));
    clip->setProducerProperty(QStringLiteral("kdenlive:speech"), QStringLiteral("<p>edited</p>"));
    REQUIRE(texts(Transcript::load(clip)) == texts(t));
    clip.reset();
    pCore->projectManager()->closeCurrentDocument(false, false);
}
