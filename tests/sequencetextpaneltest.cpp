/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "sequencefixture.hpp"
// test specific headers
#include "dialogs/textbasededit.h"
#include "dialogs/timelinetextpanel.h"
#include "timeline2/model/sequencetextsession.hpp"
#include "timeline2/model/texteditsession.hpp"
#include "timeline2/model/timelinefunctions.hpp"

#include <KActionCollection>
#include <KLocalizedString>
#include <KMessageWidget>
#include <QAction>
#include <QPushButton>

#include <QApplication>
#include <QCheckBox>
#include <QEventLoop>
#include <QLineEdit>
#include <QMouseEvent>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>

namespace {
void clickText(TimelineTextPanel &panel, const QString &text)
{
    const QTextCursor found = panel.view()->document()->find(text);
    REQUIRE_FALSE(found.isNull());
    QTextCursor cursor(panel.view()->document());
    cursor.setPosition(found.selectionStart() + 1);
    const QPoint point = panel.view()->cursorRect(cursor).center();
    QMouseEvent press(QEvent::MouseButtonPress, point, panel.view()->viewport()->mapToGlobal(point), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(panel.view()->viewport(), &press);
    QMouseEvent release(QEvent::MouseButtonRelease, point, panel.view()->viewport()->mapToGlobal(point), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(panel.view()->viewport(), &release);
}
} // namespace

TEST_CASE("SQ-5 unticking a track in the dock removes its words from the view", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("speech")}), f.audioTracks.at(0), 0);
    f.insertAudio(f.clipSaying({QStringLiteral("lyrics")}), f.audioTracks.at(1), 0);
    TimelineTextPanel panel;
    panel.setSession(std::make_unique<SequenceTextSession>(f.timeline));
    REQUIRE(panel.speechTracksBox());
    CHECK(panel.view()->toPlainText().contains(QStringLiteral("lyrics")));
    QCheckBox *a2 = nullptr;
    for (auto *box : panel.speechTracksBox()->findChildren<QCheckBox *>()) {
        if (box->property("trackId").toInt() == f.audioTracks.at(1)) {
            a2 = box;
        }
    }
    REQUIRE(a2);
    CHECK(a2->isChecked());
    a2->setChecked(false);
    CHECK_FALSE(panel.view()->toPlainText().contains(QStringLiteral("lyrics")));
    CHECK(panel.view()->toPlainText().contains(QStringLiteral("speech")));
}

TEST_CASE("SQ-8 clicking a clip divider seeks to the clip's start", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("first")}), f.audioTracks.at(0), 0);
    const QString later = f.clipSaying({QStringLiteral("second")});
    f.binModel->getClipByBinID(later)->setName(QStringLiteral("Interview take two"));
    f.insertAudio(later, f.audioTracks.at(0), 1500);
    TimelineTextPanel panel;
    panel.resize(600, 400);
    panel.show();
    panel.setSession(std::make_unique<SequenceTextSession>(f.timeline));
    int seek = -1;
    QObject::connect(&panel, &TimelineTextPanel::seekRequested, &panel, [&seek](int frame) { seek = frame; });
    clickText(panel, QStringLiteral("Interview take two"));
    CHECK(seek == 1500);
}

TEST_CASE("SQ-24 Next goes from a match in one clip to the match in the next clip", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("hello"), QStringLiteral("there")}), f.audioTracks.at(0), 0);
    f.insertAudio(f.clipSaying({QStringLiteral("well"), QStringLiteral("hello")}), f.audioTracks.at(0), 600);
    TimelineTextPanel panel;
    panel.setSession(std::make_unique<SequenceTextSession>(f.timeline));
    QVector<int> seeks;
    QObject::connect(&panel, &TimelineTextPanel::seekRequested, &panel, [&seeks](int frame) { seeks << frame; });
    panel.searchBox()->setText(QStringLiteral("hello"));
    panel.nextButton()->click();
    const int first = panel.view()->textCursor().selectionStart();
    CHECK(panel.view()->textCursor().selectedText() == QLatin1String("hello"));
    panel.nextButton()->click();
    CHECK(panel.view()->textCursor().selectedText() == QLatin1String("hello"));
    CHECK(panel.view()->textCursor().selectionStart() > first);
    CHECK(seeks == QVector<int>({25, 650}));
}

TEST_CASE("SQ-1 Edit Sequence by Text opens the whole sequence in the Speech Editor", "[sequencetext]")
{
    QObject owner;
    KActionCollection collection(&owner);
    QAction *action = SequenceTextSession::createAction(&collection, nullptr);
    REQUIRE(action);
    CHECK(collection.action(QStringLiteral("edit_sequence_by_text")) == action);
    CHECK(action->text() == i18n("Edit Sequence by Text…"));
    CHECK(collection.defaultShortcuts(action).isEmpty());

    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("hello")}), f.audioTracks.at(0), 0);
    TextBasedEdit edit;
    auto *panel = edit.findChild<TimelineTextPanel *>();
    REQUIRE(panel);
    edit.openSequence(f.timeline);
    auto *sequence = dynamic_cast<SequenceTextSession *>(panel->session());
    REQUIRE(sequence);
    CHECK(sequence->timeline() == f.timeline);
    CHECK(panel->view()->toPlainText().contains(QStringLiteral("hello")));
}

TEST_CASE("SQ-2 the Whole sequence button opens the active sequence", "[sequencetext]")
{
    SequenceFixture f;
    f.insertAudio(f.clipSaying({QStringLiteral("hello")}), f.audioTracks.at(0), 0);
    TextBasedEdit edit;
    auto *panel = edit.findChild<TimelineTextPanel *>();
    REQUIRE(panel);
    edit.timelineActivated(f.timeline);
    REQUIRE(panel->wholeSequenceButton());
    CHECK(panel->wholeSequenceButton()->isEnabled());
    panel->wholeSequenceButton()->click();
    REQUIRE(dynamic_cast<SequenceTextSession *>(panel->session()));
}

TEST_CASE("SQ-3 per-clip Edit by Text still ripples only the clip's own tracks", "[sequencetext]")
{
    SequenceFixture f;
    const int speech = f.insertAudio(f.clipSaying({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}), f.audioTracks.at(0), 0);
    const QString musicBin = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    const int music = f.insertAudio(musicBin, f.audioTracks.at(1), 300);
    TextEditSession single(f.timeline, speech);
    QString message;
    REQUIRE(single.deleteWords({1}, 0, i18n("Delete words"), message) == TextEditResult::Done);
    CHECK(f.timeline->getClipPosition(music) == 300);
    CHECK(f.timeline->getClipPlaytime(music) == 500);
}

TEST_CASE("SQ-13 a stopped or failed transcription does not restart when the sequence is edited", "[sequencetext]")
{
    SequenceFixture f;
    // No transcript: the sequence needs transcribing
    const QString untranscribed = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500);
    f.insertAudio(untranscribed, f.audioTracks.at(0), 0);
    TextBasedEdit edit;
    auto *panel = edit.findChild<TimelineTextPanel *>();
    REQUIRE(panel);
    edit.openSequence(f.timeline);
    // With a speech engine the job runs and Stop is offered; without one the transcription fails at once
    const auto actions = panel->message()->actions();
    if (!actions.isEmpty() && actions.first()->text() == i18n("Stop")) {
        actions.first()->trigger();
    } else {
        REQUIRE(panel->message()->text() == i18n("Please configure speech to text."));
    }
    panel->showMessage(QStringLiteral("sentinel"), KMessageWidget::Information);
    f.insertAudio(KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 500), f.audioTracks.at(0), 600);
    QEventLoop loop;
    QTimer::singleShot(800, &loop, &QEventLoop::quit);
    loop.exec();
    CHECK(panel->message()->text() == QLatin1String("sentinel"));
}

TEST_CASE("Untranscribed pieces with empty timeline between them show one Not transcribed line", "[sequencetext]")
{
    SequenceFixture f;
    const QString bin = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), f.binModel, 400);
    const int track = f.audioTracks.at(0);
    f.insertAudio(bin, track, 0, 400);
    for (int pos : {300, 200, 100}) {
        REQUIRE(TimelineFunctions::requestClipCut(f.timeline, f.timeline->getClipByPosition(track, pos), pos));
    }
    for (int pos : {100, 300}) {
        REQUIRE(f.timeline->requestItemDeletion(f.timeline->getClipByPosition(track, pos)));
    }
    TimelineTextPanel panel;
    panel.setSession(std::make_unique<SequenceTextSession>(f.timeline));
    CHECK(panel.view()->toPlainText().count(i18n("[Not transcribed – click to transcribe]")) == 1);
}
