/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "catch.hpp"
#include "test_utils.hpp"
// test specific headers
#include "bin/projectclip.h"
#include "core.h"
#include "dialogs/textbasededit.h"
#include "dialogs/timelinetextpanel.h"
#include "doc/docundostack.hpp"
#include "doc/kdenlivedoc.h"
#include "kdenlivesettings.h"
#include "timeline2/model/texteditsession.hpp"

#include <KMessageWidget>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QSpinBox>
#include <QTextEdit>

namespace {
struct PanelFixture
{
    std::shared_ptr<ProjectItemModel> binModel;
    std::shared_ptr<DocUndoStack> undoStack;
    std::unique_ptr<KdenliveDoc> document;
    std::shared_ptr<TimelineItemModel> timeline;
    int tidVideo{-1};
    double fps{25.};

    PanelFixture()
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
        QMap<int, QString> audioInfo;
        audioInfo.insert(1, QStringLiteral("stream1"));
        KdenliveTests::setAudioTargets(timeline, audioInfo);
        fps = pCore->getCurrentFps();
    }
    ~PanelFixture()
    {
        timeline.reset();
        pCore->projectManager()->closeCurrentDocument(false, false);
    }

    // A new bin clip with the given words (source frames, end exclusive), inserted at @p position; returns the audio clip
    int clipWithWords(const QStringList &texts, const QVector<QPair<int, int>> &frames, int position)
    {
        const QString binId = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), binModel, 500);
        Transcript t;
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
        int video = -1;
        REQUIRE(timeline->requestClipInsertion(binId, tidVideo, position, video));
        return timeline->getClipSplitPartner(video);
    }
};

void selectWord(TimelineTextPanel &panel, int visibleIndex)
{
    QTextCursor cursor = panel.view()->textCursor();
    cursor.setPosition(panel.wordPosition(visibleIndex));
    cursor.setPosition(panel.wordPosition(visibleIndex) + 1, QTextCursor::KeepAnchor);
    panel.view()->setTextCursor(cursor);
}

void key(QWidget *w, int k, const QString &text = QString())
{
    QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier, text);
    QApplication::sendEvent(w, &press);
    QKeyEvent release(QEvent::KeyRelease, k, Qt::NoModifier, text);
    QApplication::sendEvent(w, &release);
}
} // namespace

TEST_CASE("TE-18 typing and pasting change neither the transcript nor the timeline", "[textedit]")
{
    PanelFixture f;
    const int audio = f.clipWithWords({QStringLiteral("hello"), QStringLiteral("there")}, {{10, 20}, {30, 40}}, 0);
    TimelineTextPanel panel;
    panel.setSession(std::make_unique<TextEditSession>(f.timeline, audio));
    const QString before = panel.view()->toPlainText();
    REQUIRE(before.contains(QStringLiteral("hello")));
    const int undoCount = f.undoStack->count();
    key(panel.view(), Qt::Key_A, QStringLiteral("a"));
    key(panel.view(), Qt::Key_B, QStringLiteral("b"));
    QApplication::clipboard()->setText(QStringLiteral("pasted"));
    panel.view()->paste();
    REQUIRE(panel.view()->toPlainText() == before);
    REQUIRE(f.undoStack->count() == undoCount);
    REQUIRE(f.timeline->getClipPlaytime(audio) == 500);
}

TEST_CASE("TE-19 TE-20 the cut margin defaults to 2 frames and is remembered", "[textedit]")
{
    PanelFixture f;
    KdenliveSettings::self()->findItem(QStringLiteral("textEditCutMargin"))->setDefault();
    const int audio = f.clipWithWords({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}, {{90, 101}, {110, 120}, {130, 140}}, 0);
    TimelineTextPanel panel;
    panel.setSession(std::make_unique<TextEditSession>(f.timeline, audio));
    REQUIRE(panel.marginBox()->value() == 2);
    panel.marginBox()->setValue(5);
    REQUIRE(KdenliveSettings::textEditCutMargin() == 5);
    TimelineTextPanel second;
    REQUIRE(second.marginBox()->value() == 5);
    // Deleting "b" keeps 5 frames next to "a" and "c": frames 106..124 go
    selectWord(panel, 1);
    key(panel.view(), Qt::Key_Delete);
    int total = 0;
    for (int piece : panel.session()->audioPieces()) {
        total += f.timeline->getClipPlaytime(piece);
    }
    REQUIRE(total == 500 - 19);
    KdenliveSettings::self()->findItem(QStringLiteral("textEditCutMargin"))->setDefault();
}

TEST_CASE("TE-33 the word under the playhead is highlighted", "[textedit]")
{
    PanelFixture f;
    const int audio = f.clipWithWords({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}, {{10, 20}, {30, 40}, {50, 60}}, 100);
    TimelineTextPanel panel;
    panel.setSession(std::make_unique<TextEditSession>(f.timeline, audio));
    panel.setPlayhead(135);
    REQUIRE(panel.highlightedWord() == 1);
    REQUIRE(panel.view()->extraSelections().size() == 1);
    panel.setPlayhead(155);
    REQUIRE(panel.highlightedWord() == 2);
    panel.setPlayhead(125);
    REQUIRE(panel.highlightedWord() == -1);
}

TEST_CASE("TE-34 clicking a word asks to seek to it", "[textedit]")
{
    PanelFixture f;
    const int audio = f.clipWithWords({QStringLiteral("alpha"), QStringLiteral("beta"), QStringLiteral("gamma")}, {{10, 20}, {30, 40}, {50, 60}}, 100);
    TimelineTextPanel panel;
    panel.resize(400, 300);
    panel.show();
    panel.setSession(std::make_unique<TextEditSession>(f.timeline, audio));
    QList<int> seek;
    QObject::connect(&panel, &TimelineTextPanel::seekRequested, [&seek](int frame) { seek << frame; });
    QTextCursor cursor = panel.view()->textCursor();
    cursor.setPosition(panel.wordPosition(2) + 1);
    const QPoint point = panel.view()->cursorRect(cursor).center();
    QMouseEvent press(QEvent::MouseButtonPress, point, panel.view()->viewport()->mapToGlobal(point), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(panel.view()->viewport(), &press);
    QMouseEvent release(QEvent::MouseButtonRelease, point, panel.view()->viewport()->mapToGlobal(point), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(panel.view()->viewport(), &release);
    REQUIRE(seek.count() == 1);
    REQUIRE(seek.first() == 150);
}

TEST_CASE("TE-6 loading another clip replaces the transcript", "[textedit]")
{
    PanelFixture f;
    const int first = f.clipWithWords({QStringLiteral("first")}, {{10, 20}}, 0);
    const int second = f.clipWithWords({QStringLiteral("second")}, {{10, 20}}, 600);
    TimelineTextPanel panel;
    panel.setSession(std::make_unique<TextEditSession>(f.timeline, first));
    REQUIRE(panel.view()->toPlainText().contains(QStringLiteral("first")));
    panel.setSession(std::make_unique<TextEditSession>(f.timeline, second));
    REQUIRE(panel.view()->toPlainText().contains(QStringLiteral("second")));
    REQUIRE_FALSE(panel.view()->toPlainText().contains(QStringLiteral("first")));
}

TEST_CASE("TE-8 VOSK use offers to install Whisper", "[textedit]")
{
    TimelineTextPanel panel;
    int install = 0;
    QObject::connect(&panel, &TimelineTextPanel::installWhisperRequested, [&install]() { ++install; });
    panel.showEngineNotice(SpeechEngine::Whisper);
    REQUIRE_FALSE(panel.message()->isVisibleTo(&panel));
    panel.showEngineNotice(SpeechEngine::Vosk);
    REQUIRE(panel.message()->isVisibleTo(&panel));
    const auto actions = panel.message()->actions();
    REQUIRE(actions.size() == 1);
    REQUIRE(actions.first()->text() == i18n("Install Whisper"));
    actions.first()->trigger();
    REQUIRE(install == 1);
}

TEST_CASE("TE-5 the load button is enabled only for one clip or one A/V pair", "[textedit]")
{
    PanelFixture f;
    const int first = f.clipWithWords({QStringLiteral("first")}, {{10, 20}}, 0);
    const int second = f.clipWithWords({QStringLiteral("second")}, {{10, 20}}, 600);
    TimelineTextPanel panel;
    panel.followSelection(f.timeline);
    REQUIRE_FALSE(panel.loadButton()->isEnabled());
    REQUIRE(f.timeline->requestSetSelection({first}));
    REQUIRE(panel.loadButton()->isEnabled());
    REQUIRE(f.timeline->requestSetSelection({first, second}));
    REQUIRE_FALSE(panel.loadButton()->isEnabled());
    REQUIRE(f.timeline->requestClearSelection());
    REQUIRE_FALSE(panel.loadButton()->isEnabled());
}

TEST_CASE("The Speech Editor lets go of a timeline clip when its sequence or project closes", "[textedit]")
{
    PanelFixture f;
    const int audio = f.clipWithWords({QStringLiteral("alpha")}, {{10, 20}}, 0);
    TextBasedEdit edit;
    auto *panel = edit.findChild<TimelineTextPanel *>();
    REQUIRE(panel);
    edit.openTimelineClip(f.timeline, audio);
    REQUIRE(panel->session());
    // Another sequence closing changes nothing
    edit.timelineClosed(nullptr);
    REQUIRE(panel->session());
    edit.timelineClosed(f.timeline.get());
    REQUIRE_FALSE(panel->session());
    edit.openTimelineClip(f.timeline, audio);
    REQUIRE(panel->session());
    edit.closeTimelineSession();
    REQUIRE_FALSE(panel->session());
}
