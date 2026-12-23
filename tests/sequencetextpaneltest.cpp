/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "sequencefixture.hpp"
// test specific headers
#include "dialogs/timelinetextpanel.h"
#include "timeline2/model/sequencetextsession.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QTextDocument>
#include <QTextEdit>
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
