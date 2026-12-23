/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "timeline2/model/texteditsession.hpp"
#include "timeline2/model/textsession.hpp"

#include <QTimer>
#include <QWidget>
#include <memory>

class KMessageWidget;
class QAction;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTextEdit;
class QToolButton;

/** @brief The Speech Editor's timeline mode: the live transcript of one timeline clip, where deleting, muting or bleeping
 *  words edits the clip */
class TimelineTextPanel : public QWidget
{
    Q_OBJECT

public:
    explicit TimelineTextPanel(QWidget *parent = nullptr);
    ~TimelineTextPanel() override;
    /** @brief Shows @p session's clip, replacing the one shown */
    void setSession(std::unique_ptr<TextSession> session);
    TextSession *session();
    /** @brief The row of speech track checkboxes, shown for a whole sequence only */
    QWidget *speechTracksBox();
    QTextEdit *view();
    QSpinBox *marginBox();
    KMessageWidget *message();
    /** @brief Document position of the first character of visibleWords()[@p visibleIndex], -1 if none */
    int wordPosition(int visibleIndex) const;
    /** @brief Index of the highlighted word, -1 if none */
    int highlightedWord() const;
    /** @brief Highlights the word playing at timeline @p frame */
    void setPlayhead(int frame);
    /** @brief Says that VOSK was used when Whisper is missing, with an "Install Whisper" action */
    void showEngineNotice(SpeechEngine engine);
    /** @brief Shows @p text in the message line; @p action is added as its only action when given */
    void showMessage(const QString &text, int type, QAction *action = nullptr);
    void hideMessage();
    /** @brief Enables the load button only while @p timeline's selection is one clip or one A/V pair */
    void followSelection(const std::shared_ptr<TimelineItemModel> &timeline);
    QPushButton *loadButton();
    /** @brief Opens the whole sequence the panel follows */
    QPushButton *wholeSequenceButton();
    /** @brief The sequence whose selection the panel follows (the active one), nullptr if none */
    std::shared_ptr<TimelineItemModel> followedTimeline() const;
    QLineEdit *searchBox();
    QToolButton *nextButton();
    QToolButton *previousButton();
    /** @brief Deletes the selected words: the match Next/Previous went to, shown in orange */
    QPushButton *deleteMatchButton();
    /** @brief "3 of 12", "12 matches" or "No matches" */
    QLabel *matchLabel();

public Q_SLOTS:
    /** @brief Rebuilds the transcript from the words still in the timeline */
    void refresh();

Q_SIGNALS:
    void seekRequested(int frame);
    void installWhisperRequested();
    void transcribeRequested();
    void loadSelectedRequested();
    void wholeSequenceRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct WordRange
    {
        int from;
        int to;
    };
    std::unique_ptr<TextSession> m_session;
    QWidget *m_tracksBox;
    /** @brief Audio tracks the checkbox row was built for */
    QVector<int> m_tracksShown;
    void updateTracksBox();
    struct DividerRange
    {
        int from;
        int to;
        int frame;
    };
    QVector<DividerRange> m_dividers;
    QPushButton *m_load;
    QPushButton *m_wholeSequence;
    std::weak_ptr<TimelineItemModel> m_selectionTimeline;
    QMetaObject::Connection m_selectionConnection;
    void updateLoadButton();
    QTextEdit *m_view;
    QSpinBox *m_margin;
    KMessageWidget *m_message;
    QLineEdit *m_search;
    QToolButton *m_next;
    QToolButton *m_previous;
    QLabel *m_matchLabel;
    QPushButton *m_deleteMatch;
    void updateDeleteMatchButton();
    /** @brief Visible indexes of the words matching the search, and the one Next/Previous went to (-1: none yet) */
    QVector<int> m_matches;
    int m_currentMatch{-1};
    /** @brief Goes to the next (@p step 1) or previous (-1) match: selects it, scrolls to it and seeks to it */
    void goToMatch(int step);
    void updateMatchLabel();
    void setFontSize(double size);
    QAction *m_installWhisper;
    QTimer m_refreshTimer;
    QVector<WordRange> m_ranges;
    QVector<WordRange> m_untranscribed;
    QVector<QMetaObject::Connection> m_modelConnections;
    int m_highlighted{-1};
    QPoint m_pressPos;
    /** @brief Indexes of the words touched by the text selection */
    QVector<int> selectedWords() const;
    /** @brief Index of the word at document position @p pos, -1 if none */
    int wordAt(int pos) const;
    void report(TextEditResult result, const QString &message);
    /** @brief Deletes the selected words; true if they were deleted */
    bool deleteSelection();
    void muteSelection();
    void bleepSelection();
    void showContextMenu(const QPoint &pos);
    void chooseBleepSound();
    void updateHighlight();
};
