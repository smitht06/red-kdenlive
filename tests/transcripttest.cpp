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

TEST_CASE("TE-7 TE-8 Whisper is preferred and VOSK is the fallback with an install offer", "[textedit]")
{
    REQUIRE(Transcript::chooseEngine(true, true) == SpeechEngine::Whisper);
    REQUIRE(Transcript::chooseEngine(true, false) == SpeechEngine::Whisper);
    REQUIRE(Transcript::chooseEngine(false, true) == SpeechEngine::Vosk);
    REQUIRE(Transcript::chooseEngine(false, false) == SpeechEngine::None);
    REQUIRE(Transcript::offerWhisperInstall(SpeechEngine::Vosk));
    REQUIRE_FALSE(Transcript::offerWhisperInstall(SpeechEngine::Whisper));
    REQUIRE_FALSE(Transcript::offerWhisperInstall(SpeechEngine::None));
}

TEST_CASE("VOSK output becomes words in source seconds", "[textedit]")
{
    const QByteArray json(R"({"result":[{"start":1.0,"end":1.4,"word":"hello"},{"start":1.5,"end":1.9,"word":"there"}],"text":"hello there"})");
    const auto words = Transcript::parseVosk(json, 10.);
    REQUIRE(words.size() == 2);
    REQUIRE(words.at(0).text == QStringLiteral("hello"));
    REQUIRE(words.at(0).start == Approx(11.));
    REQUIRE(words.at(0).end == Approx(11.4));
    REQUIRE(words.at(0).sentenceStart);
    REQUIRE(words.at(1).text == QStringLiteral("there"));
    REQUIRE(words.at(1).start == Approx(11.5));
    REQUIRE_FALSE(words.at(1).sentenceStart);
    REQUIRE(Transcript::parseVosk(QByteArray(R"({"text":""})"), 0.).isEmpty());
}

TEST_CASE("Whisper output becomes words in source seconds", "[textedit]")
{
    const auto words = Transcript::parseWhisper(QStringLiteral("[0>2]\n[0.1>0.5]Um,\n[0.6>1.0]hi\n[2.5>4]\n[2.6>3.0]bye\n"), 10.);
    REQUIRE(words.size() == 3);
    REQUIRE(words.at(0).text == QStringLiteral("Um,"));
    REQUIRE(words.at(0).start == Approx(10.1));
    REQUIRE(words.at(0).end == Approx(10.5));
    REQUIRE(words.at(0).sentenceStart);
    REQUIRE(words.at(1).text == QStringLiteral("hi"));
    REQUIRE(words.at(1).start == Approx(10.6));
    REQUIRE_FALSE(words.at(1).sentenceStart);
    REQUIRE(words.at(2).text == QStringLiteral("bye"));
    REQUIRE(words.at(2).sentenceStart);
    REQUIRE(Transcript::parseWhisper(QStringLiteral("Detected language: English\n"), 0.).isEmpty());
}

TEST_CASE("TE-9 the job only transcribes the used range", "[textedit]")
{
    const QStringList whisper = Transcript::jobArguments(SpeechEngine::Whisper, QStringLiteral("whisper.py"), QStringLiteral("/a/b.mp4"), 10., 20.,
                                                         QStringLiteral("base"), QString(), QStringLiteral("en"), QStringLiteral("/tmp/x.wav"));
    REQUIRE(whisper.first() == QStringLiteral("whisper.py"));
    REQUIRE(whisper.contains(QStringLiteral("--in_point=10")));
    REQUIRE(whisper.contains(QStringLiteral("--out_point=10")));
    REQUIRE(whisper.contains(QStringLiteral("--model=base")));
    REQUIRE(whisper.contains(QStringLiteral("--task=transcribe")));
    REQUIRE(whisper.contains(QStringLiteral("--temporary_file=/tmp/x.wav")));
    const QStringList vosk = Transcript::jobArguments(SpeechEngine::Vosk, QStringLiteral("vosk.py"), QStringLiteral("/a/b.mp4"), 10., 20.,
                                                      QStringLiteral("small-en"), QStringLiteral("/models"), QString(), QString());
    REQUIRE(vosk.contains(QStringLiteral("--model_directory=/models")));
    REQUIRE(vosk.contains(QStringLiteral("--model=small-en")));
    REQUIRE(vosk.contains(QStringLiteral("--in_point=10")));
    REQUIRE(vosk.contains(QStringLiteral("--out_point=10")));
}

TEST_CASE("TE-30 filler words are sounds only", "[textedit]")
{
    const QStringList words = QStringLiteral("Um, so the umbrella, uhh, broke").split(QLatin1Char(' '));
    REQUIRE(Transcript::isFiller(words.at(0)));
    REQUIRE_FALSE(Transcript::isFiller(words.at(1)));
    REQUIRE_FALSE(Transcript::isFiller(words.at(3)));
    REQUIRE(Transcript::isFiller(words.at(4)));
    REQUIRE_FALSE(Transcript::isFiller(words.at(5)));
    for (const char *filler : {"um", "uh", "er", "erm", "ah", "hmm", "mm", "Ummm", "hmmm", "Errr.", "Ahh!", "mmm"}) {
        INFO(filler);
        REQUIRE(Transcript::isFiller(QString::fromLatin1(filler)));
    }
    for (const char *word : {"m", "a", "like", "so", "her", "hum", "umbrella", "ermine", ""}) {
        INFO(word);
        REQUIRE_FALSE(Transcript::isFiller(QString::fromLatin1(word)));
    }
    REQUIRE(Transcript::normalized(QStringLiteral("\"Hello,\"")) == QStringLiteral("hello"));
}

TEST_CASE("TE-35 search matches whole words only", "[textedit]")
{
    const auto matches = Transcript::findMatches({QStringLiteral("Hell,"), QStringLiteral("hello,"), QStringLiteral("shell")}, QStringLiteral("hell"));
    REQUIRE(matches.size() == 1);
    REQUIRE(matches.at(0) == QVector<int>({0}));
    REQUIRE(Transcript::findMatches({QStringLiteral("a")}, QStringLiteral("  ")).isEmpty());
}

TEST_CASE("TE-36 a phrase matches consecutive words only", "[textedit]")
{
    const QStringList words = QStringLiteral("oh my god it is my god").split(QLatin1Char(' '));
    const auto matches = Transcript::findMatches(words, QStringLiteral("Oh my God!"));
    REQUIRE(matches.size() == 1);
    REQUIRE(matches.at(0) == QVector<int>({0, 1, 2}));
    REQUIRE(Transcript::findMatches(words, QStringLiteral("my god")).size() == 2);
}

TEST_CASE("VOSK's full output is split into sentences", "[textedit]")
{
    const QByteArray out("ANALYSING SOURCE FILE: x.\n{\n  \"result\" : "
                         "[{\"start\":1.0,\"end\":1.4,\"word\":\"one\"},{\"start\":1.5,\"end\":1.9,\"word\":\"two\"}],\n  \"text\" : \"one "
                         "two\"\n}{\n  \"result\" : [{\"start\":3.0,\"end\":3.4,\"word\":\"three\"}],\n  \"text\" : \"three\"\n}{\"text\" : \"\"}");
    const auto words = Transcript::parseVoskOutput(out, 10.);
    REQUIRE(words.size() == 3);
    REQUIRE(words.at(0).sentenceStart);
    REQUIRE_FALSE(words.at(1).sentenceStart);
    REQUIRE(words.at(2).text == QStringLiteral("three"));
    REQUIRE(words.at(2).sentenceStart);
    REQUIRE(words.at(2).start == Approx(13.));
}
