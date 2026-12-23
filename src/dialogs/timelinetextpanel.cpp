/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "timelinetextpanel.h"
#include "kdenlivesettings.h"
#include "timeline2/model/sequencetextsession.hpp"
#include "timeline2/model/timelineitemmodel.hpp"

#include <KColorScheme>
#include <KLocalizedString>
#include <KMessageWidget>
#include <QAction>
#include <QCheckBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextEdit>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <limits>

TimelineTextPanel::TimelineTextPanel(QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_message = new KMessageWidget(this);
    m_message->setCloseButtonVisible(true);
    m_message->setWordWrap(true);
    m_message->hide();
    layout->addWidget(m_message);
    m_installWhisper = new QAction(i18n("Install Whisper"), this);
    connect(m_installWhisper, &QAction::triggered, this, &TimelineTextPanel::installWhisperRequested);

    auto *top = new QHBoxLayout;
    m_load = new QPushButton(i18n("Load Selected Timeline Clip"), this);
    m_load->setToolTip(i18n("Edit the clip selected in the timeline by text"));
    m_load->setEnabled(false);
    connect(m_load, &QPushButton::clicked, this, &TimelineTextPanel::loadSelectedRequested);
    top->addWidget(m_load);
    m_wholeSequence = new QPushButton(i18n("Whole Sequence"), this);
    m_wholeSequence->setToolTip(i18n("Edit the whole sequence by text: deleting words cuts every track"));
    m_wholeSequence->setEnabled(false);
    connect(m_wholeSequence, &QPushButton::clicked, this, &TimelineTextPanel::wholeSequenceRequested);
    top->addWidget(m_wholeSequence);
    top->addStretch();
    auto *marginLabel = new QLabel(i18n("Cut margin:"), this);
    m_margin = new QSpinBox(this);
    m_margin->setRange(0, 25);
    m_margin->setSuffix(i18nc("frames", " frames"));
    m_margin->setToolTip(i18n("Frames kept next to the remaining words when words are cut"));
    m_margin->setValue(KdenliveSettings::textEditCutMargin());
    connect(m_margin, &QSpinBox::valueChanged, this, [](int value) { KdenliveSettings::setTextEditCutMargin(value); });
    marginLabel->setBuddy(m_margin);
    top->addWidget(marginLabel);
    top->addWidget(m_margin);
    layout->addLayout(top);

    m_tracksBox = new QWidget(this);
    auto *tracksRow = new QHBoxLayout(m_tracksBox);
    tracksRow->setContentsMargins(0, 0, 0, 0);
    tracksRow->addWidget(new QLabel(i18n("Speech tracks:"), m_tracksBox));
    tracksRow->addStretch();
    m_tracksBox->setToolTip(i18n("Only the words of ticked tracks are shown; untick music or sound effects"));
    m_tracksBox->hide();
    layout->addWidget(m_tracksBox);

    m_view = new QTextEdit(this);
    m_view->setReadOnly(true);
    m_view->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->installEventFilter(this);
    m_view->viewport()->installEventFilter(this);
    connect(m_view, &QTextEdit::customContextMenuRequested, this, &TimelineTextPanel::showContextMenu);
    // The match Next/Previous goes to is the selection: orange, unlike the playing word, which uses the accent colour
    QPalette viewPalette = m_view->palette();
    for (auto group : {QPalette::Active, QPalette::Inactive}) {
        viewPalette.setColor(group, QPalette::Highlight, QColor(255, 150, 50));
        viewPalette.setColor(group, QPalette::HighlightedText, Qt::black);
    }
    m_view->setPalette(viewPalette);
    setFontSize(KdenliveSettings::subtitleEditFontSize() > 0 ? KdenliveSettings::subtitleEditFontSize() : font().pointSizeF() * 1.5);
    layout->addWidget(m_view, 1);

    auto *searchRow = new QHBoxLayout;
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(i18n("Find words…"));
    m_search->setClearButtonEnabled(true);
    m_search->installEventFilter(this);
    searchRow->addWidget(m_search, 1);
    m_previous = new QToolButton(this);
    m_previous->setIcon(QIcon::fromTheme(QStringLiteral("go-up")));
    m_previous->setToolTip(i18n("Previous match (Shift+Enter)"));
    m_previous->setEnabled(false);
    connect(m_previous, &QToolButton::clicked, this, [this]() { goToMatch(-1); });
    m_next = new QToolButton(this);
    m_next->setIcon(QIcon::fromTheme(QStringLiteral("go-down")));
    m_next->setToolTip(i18n("Next match (Enter)"));
    m_next->setEnabled(false);
    connect(m_next, &QToolButton::clicked, this, [this]() { goToMatch(1); });
    m_matchLabel = new QLabel(this);
    m_deleteMatch = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-delete")), i18n("Delete"), this);
    m_deleteMatch->setToolTip(i18n("Delete the highlighted match (Delete key)"));
    m_deleteMatch->setEnabled(false);
    connect(m_deleteMatch, &QPushButton::clicked, this, [this]() {
        const bool wasCurrent = m_currentMatch >= 0 && selectedWords().contains(m_matches.value(m_currentMatch, -1));
        if (deleteSelection() && wasCurrent) {
            // The following match takes its place in the list: Next goes to it
            --m_currentMatch;
        }
    });
    connect(m_view, &QTextEdit::selectionChanged, this, &TimelineTextPanel::updateDeleteMatchButton);
    searchRow->addWidget(m_previous);
    searchRow->addWidget(m_next);
    searchRow->addWidget(m_matchLabel);
    searchRow->addWidget(m_deleteMatch);
    auto *deleteAll = new QPushButton(i18n("Delete All Matches"), this);
    auto *muteAll = new QPushButton(i18n("Mute All Matches"), this);
    auto *bleepAll = new QPushButton(i18n("Bleep All Matches"), this);
    connect(deleteAll, &QPushButton::clicked, this, [this]() {
        if (m_session) {
            QString message;
            report(m_session->deleteMatches(m_search->text(), m_margin->value(), message), message);
        }
    });
    connect(muteAll, &QPushButton::clicked, this, [this]() {
        if (m_session) {
            QString message;
            report(m_session->muteMatches(m_search->text(), message), message);
        }
    });
    connect(bleepAll, &QPushButton::clicked, this, [this]() {
        if (m_session) {
            QString message;
            report(m_session->bleepMatches(m_search->text(), message), message);
        }
    });
    connect(m_search, &QLineEdit::textChanged, this, [this]() {
        m_currentMatch = -1;
        refresh();
    });
    searchRow->addWidget(deleteAll);
    searchRow->addWidget(muteAll);
    searchRow->addWidget(bleepAll);
    layout->addLayout(searchRow);

    auto *actions = new QHBoxLayout;
    auto *fillers = new QPushButton(i18n("Remove Filler Words"), this);
    connect(fillers, &QPushButton::clicked, this, [this]() {
        if (m_session) {
            QString message;
            report(m_session->removeFillers(m_margin->value(), message), message);
        }
    });
    auto *silence = new QPushButton(i18n("Remove Silence"), this);
    silence->setToolTip(i18n("Cut every \"No speech\" part of the clip"));
    connect(silence, &QPushButton::clicked, this, [this]() {
        if (m_session) {
            QString message;
            report(m_session->removeNoSpeech(m_margin->value(), message), message);
        }
    });
    auto *sound = new QPushButton(i18n("Bleep Sound…"), this);
    sound->setToolTip(i18n("Choose the sound used to bleep words"));
    connect(sound, &QPushButton::clicked, this, &TimelineTextPanel::chooseBleepSound);
    actions->addWidget(fillers);
    actions->addWidget(silence);
    actions->addStretch();
    actions->addWidget(sound);
    layout->addLayout(actions);

    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(0);
    connect(&m_refreshTimer, &QTimer::timeout, this, &TimelineTextPanel::refresh);
}

TimelineTextPanel::~TimelineTextPanel() = default;

void TimelineTextPanel::followSelection(const std::shared_ptr<TimelineItemModel> &timeline)
{
    disconnect(m_selectionConnection);
    m_selectionTimeline = timeline;
    if (timeline) {
        m_selectionConnection = connect(timeline.get(), &TimelineModel::selectionChanged, this, &TimelineTextPanel::updateLoadButton);
    }
    updateLoadButton();
}

QPushButton *TimelineTextPanel::loadButton()
{
    return m_load;
}

QPushButton *TimelineTextPanel::wholeSequenceButton()
{
    return m_wholeSequence;
}

std::shared_ptr<TimelineItemModel> TimelineTextPanel::followedTimeline() const
{
    return m_selectionTimeline.lock();
}

void TimelineTextPanel::updateLoadButton()
{
    const auto timeline = m_selectionTimeline.lock();
    m_load->setEnabled(timeline && TextEditSession::loadableClip(timeline, timeline->getCurrentSelection()) > -1);
    m_wholeSequence->setEnabled(timeline != nullptr);
}

void TimelineTextPanel::setSession(std::unique_ptr<TextSession> session)
{
    for (const auto &connection : std::as_const(m_modelConnections)) {
        disconnect(connection);
    }
    m_modelConnections.clear();
    m_session = std::move(session);
    m_highlighted = -1;
    hideMessage();
    if (m_session && m_session->timeline()) {
        auto *model = m_session->timeline().get();
        const auto schedule = [this]() { m_refreshTimer.start(); };
        m_modelConnections << connect(model, &QAbstractItemModel::rowsInserted, this, schedule);
        m_modelConnections << connect(model, &QAbstractItemModel::rowsRemoved, this, schedule);
        m_modelConnections << connect(model, &QAbstractItemModel::dataChanged, this, schedule);
        m_modelConnections << connect(model, &QAbstractItemModel::modelReset, this, schedule);
    }
    refresh();
}

TextSession *TimelineTextPanel::session()
{
    return m_session.get();
}

QWidget *TimelineTextPanel::speechTracksBox()
{
    return m_tracksBox;
}

void TimelineTextPanel::updateTracksBox()
{
    auto *sequence = dynamic_cast<SequenceTextSession *>(m_session.get());
    if (!sequence) {
        m_tracksBox->hide();
        return;
    }
    auto *row = static_cast<QHBoxLayout *>(m_tracksBox->layout());
    const QVector<int> tracks = sequence->audioTracks();
    if (tracks != m_tracksShown) {
        qDeleteAll(m_tracksBox->findChildren<QCheckBox *>());
        int index = 1;
        for (int tid : tracks) {
            auto *box = new QCheckBox(sequence->timeline()->getTrackFullName(tid), m_tracksBox);
            box->setProperty("trackId", tid);
            row->insertWidget(index++, box);
            connect(box, &QCheckBox::toggled, this, [this, tid](bool on) {
                if (auto *seq = dynamic_cast<SequenceTextSession *>(m_session.get())) {
                    seq->setSpeechTrack(tid, on);
                    refresh();
                }
            });
        }
        m_tracksShown = tracks;
    }
    for (auto *box : m_tracksBox->findChildren<QCheckBox *>()) {
        const QSignalBlocker blocker(box);
        box->setChecked(sequence->isSpeechTrack(box->property("trackId").toInt()));
    }
    m_tracksBox->show();
}

QTextEdit *TimelineTextPanel::view()
{
    return m_view;
}

QSpinBox *TimelineTextPanel::marginBox()
{
    return m_margin;
}

KMessageWidget *TimelineTextPanel::message()
{
    return m_message;
}

int TimelineTextPanel::wordPosition(int visibleIndex) const
{
    return visibleIndex >= 0 && visibleIndex < m_ranges.size() ? m_ranges.at(visibleIndex).from : -1;
}

int TimelineTextPanel::highlightedWord() const
{
    return m_highlighted;
}

void TimelineTextPanel::refresh()
{
    m_ranges.clear();
    m_untranscribed.clear();
    m_dividers.clear();
    if (auto *sequence = dynamic_cast<SequenceTextSession *>(m_session.get())) {
        sequence->sync();
    }
    updateTracksBox();
    m_matches.clear();
    const int scroll = m_view->verticalScrollBar() ? m_view->verticalScrollBar()->value() : 0;
    m_view->clear();
    if (!m_session) {
        updateMatchLabel();
        updateHighlight();
        return;
    }
    const auto words = m_session->visibleWords();
    const auto gaps = m_session->untranscribedSpans();
    const auto dividers = m_session->dividers();
    if (!m_search->text().trimmed().isEmpty()) {
        m_matches = m_session->matches(m_search->text());
    }
    if (m_currentMatch >= m_matches.size()) {
        m_currentMatch = -1;
    }
    const KColorScheme scheme(palette().currentColorGroup(), KColorScheme::View);
    QTextCharFormat plain;
    QTextCharFormat filler;
    filler.setForeground(scheme.foreground(KColorScheme::InactiveText));
    filler.setToolTip(i18n("Filler word"));
    QTextCharFormat muted;
    muted.setFontStrikeOut(true);
    muted.setForeground(scheme.foreground(KColorScheme::InactiveText));
    muted.setToolTip(i18n("Muted"));
    QTextCharFormat bleeped = muted;
    bleeped.setForeground(scheme.foreground(KColorScheme::NegativeText));
    bleeped.setToolTip(i18n("Bleeped"));
    QTextCharFormat note;
    note.setFontItalic(true);
    note.setForeground(scheme.foreground(KColorScheme::InactiveText));
    QTextCharFormat untranscribed = note;
    untranscribed.setForeground(scheme.foreground(KColorScheme::LinkText));
    untranscribed.setFontUnderline(true);
    untranscribed.setToolTip(i18n("Click to transcribe this part"));

    QTextCharFormat dividerFormat = note;
    dividerFormat.setFontItalic(false);
    dividerFormat.setFontWeight(QFont::Bold);
    dividerFormat.setToolTip(i18n("Click to go to the start of this clip"));

    QTextCursor cursor(m_view->document());
    const int margin = m_margin->value();
    int dividerIndex = 0;
    bool afterDivider = false;
    int gapIndex = 0;
    bool firstBlock = true;
    const auto newBlock = [&]() {
        if (!firstBlock) {
            cursor.insertBlock();
        }
        firstBlock = false;
    };
    // True while the last line written is a "Not transcribed" one: back-to-back parts share it
    bool gapShown = false;
    const auto insertGapsBefore = [&](int frame) {
        while (gapIndex < gaps.size() && gaps.at(gapIndex).first <= frame) {
            if (gapShown) {
                ++gapIndex;
                continue;
            }
            gapShown = true;
            newBlock();
            const int from = cursor.position();
            cursor.insertText(i18n("[Not transcribed – click to transcribe]"), untranscribed);
            m_untranscribed << WordRange{from, cursor.position()};
            ++gapIndex;
            firstBlock = false;
        }
    };
    const auto noSpeech = [&](int from, int to) {
        if (to - from > 2 * margin + 1) {
            newBlock();
            cursor.insertText(i18n("No speech"), note);
        }
    };
    const auto insertDivider = [&](const ClipDivider &d) {
        gapShown = false;
        newBlock();
        const int from = cursor.position();
        cursor.insertText(d.transcribable ? d.name : i18n("%1 – cannot be transcribed", d.name), dividerFormat);
        m_dividers << DividerRange{from, cursor.position(), d.frame};
        afterDivider = true;
    };
    int previousEnd = -1;
    for (int i = 0; i < words.size(); ++i) {
        const VisibleWord &v = words.at(i);
        insertGapsBefore(v.start);
        while (dividerIndex < dividers.size() &&
               (dividers.at(dividerIndex).firstWord == i || (dividers.at(dividerIndex).firstWord < 0 && dividers.at(dividerIndex).frame <= v.start))) {
            insertDivider(dividers.at(dividerIndex++));
            previousEnd = -1;
        }
        const bool sentence = m_session->wordOf(v).sentenceStart || i == 0 || afterDivider;
        afterDivider = false;
        if (sentence) {
            if (previousEnd >= 0) {
                noSpeech(previousEnd, v.start);
            }
            newBlock();
        }
        QTextCharFormat format = plain;
        if (v.bleeped) {
            format = bleeped;
        } else if (v.muted) {
            format = muted;
        } else if (Transcript::isFiller(m_session->wordOf(v).text)) {
            format = filler;
        }
        gapShown = false;
        const int from = cursor.position();
        cursor.insertText(m_session->wordOf(v).text, format);
        m_ranges << WordRange{from, cursor.position()};
        cursor.insertText(QStringLiteral(" "), plain);
        previousEnd = v.end;
    }
    insertGapsBefore(std::numeric_limits<int>::max());
    while (dividerIndex < dividers.size()) {
        insertDivider(dividers.at(dividerIndex++));
    }
    if (m_view->verticalScrollBar()) {
        m_view->verticalScrollBar()->setValue(scroll);
    }
    if (m_highlighted >= m_ranges.size()) {
        m_highlighted = -1;
    }
    updateMatchLabel();
    updateDeleteMatchButton();
    updateHighlight();
}

QLineEdit *TimelineTextPanel::searchBox()
{
    return m_search;
}

QToolButton *TimelineTextPanel::nextButton()
{
    return m_next;
}

QToolButton *TimelineTextPanel::previousButton()
{
    return m_previous;
}

QPushButton *TimelineTextPanel::deleteMatchButton()
{
    return m_deleteMatch;
}

void TimelineTextPanel::updateDeleteMatchButton()
{
    m_deleteMatch->setEnabled(m_session && m_view->textCursor().hasSelection());
}

QLabel *TimelineTextPanel::matchLabel()
{
    return m_matchLabel;
}

void TimelineTextPanel::updateMatchLabel()
{
    m_next->setEnabled(!m_matches.isEmpty());
    m_previous->setEnabled(!m_matches.isEmpty());
    if (m_search->text().trimmed().isEmpty() || !m_session) {
        m_matchLabel->clear();
    } else if (m_matches.isEmpty()) {
        m_matchLabel->setText(i18n("No matches"));
    } else if (m_currentMatch >= 0) {
        m_matchLabel->setText(i18n("%1 of %2", m_currentMatch + 1, m_matches.size()));
    } else {
        m_matchLabel->setText(i18np("%1 match", "%1 matches", m_matches.size()));
    }
}

void TimelineTextPanel::goToMatch(int step)
{
    if (m_matches.isEmpty() || !m_session) {
        return;
    }
    const int count = int(m_matches.size());
    if (m_currentMatch < 0) {
        // Start from the word playing now
        if (step > 0) {
            m_currentMatch = 0;
            while (m_currentMatch < count && m_matches.at(m_currentMatch) <= m_highlighted) {
                ++m_currentMatch;
            }
            m_currentMatch %= count;
        } else {
            m_currentMatch = count - 1;
            while (m_currentMatch >= 0 && m_highlighted >= 0 && m_matches.at(m_currentMatch) >= m_highlighted) {
                --m_currentMatch;
            }
            m_currentMatch = (m_currentMatch + count) % count;
        }
    } else {
        m_currentMatch = (m_currentMatch + step + count) % count;
    }
    const int word = m_matches.at(m_currentMatch);
    if (word < m_ranges.size()) {
        QTextCursor cursor(m_view->document());
        cursor.setPosition(m_ranges.at(word).from);
        cursor.setPosition(m_ranges.at(word).to, QTextCursor::KeepAnchor);
        m_view->setTextCursor(cursor);
        m_view->ensureCursorVisible();
    }
    updateMatchLabel();
    Q_EMIT seekRequested(m_session->wordStartFrame(word));
}

void TimelineTextPanel::setFontSize(double size)
{
    size = std::clamp(size, 6., 72.);
    QFont font = m_view->document()->defaultFont();
    font.setPointSizeF(size);
    m_view->document()->setDefaultFont(font);
}

void TimelineTextPanel::setPlayhead(int frame)
{
    const int word = m_session ? m_session->wordAtFrame(frame) : -1;
    if (word != m_highlighted) {
        m_highlighted = word;
        updateHighlight();
    }
}

void TimelineTextPanel::updateHighlight()
{
    QList<QTextEdit::ExtraSelection> selections;
    // Search matches in yellow, like a browser's find
    for (int word : std::as_const(m_matches)) {
        if (word < m_ranges.size()) {
            QTextEdit::ExtraSelection selection;
            selection.cursor = QTextCursor(m_view->document());
            selection.cursor.setPosition(m_ranges.at(word).from);
            selection.cursor.setPosition(m_ranges.at(word).to, QTextCursor::KeepAnchor);
            selection.format.setBackground(QColor(255, 222, 89));
            selection.format.setForeground(Qt::black);
            selections << selection;
        }
    }
    if (m_highlighted >= 0 && m_highlighted < m_ranges.size()) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(m_view->document());
        selection.cursor.setPosition(m_ranges.at(m_highlighted).from);
        selection.cursor.setPosition(m_ranges.at(m_highlighted).to, QTextCursor::KeepAnchor);
        selection.format.setBackground(palette().highlight());
        selection.format.setForeground(palette().highlightedText());
        selections << selection;
    }
    m_view->setExtraSelections(selections);
}

void TimelineTextPanel::showEngineNotice(SpeechEngine engine)
{
    if (Transcript::offerWhisperInstall(engine)) {
        showMessage(i18n("Whisper is not installed, so VOSK is used. Whisper recognizes words more accurately."), KMessageWidget::Information,
                    m_installWhisper);
    } else {
        hideMessage();
    }
}

void TimelineTextPanel::showMessage(const QString &text, int type, QAction *action)
{
    const auto actions = m_message->actions();
    for (QAction *a : actions) {
        m_message->removeAction(a);
    }
    if (action) {
        m_message->addAction(action);
    }
    m_message->setMessageType(KMessageWidget::MessageType(type));
    m_message->setText(text);
    m_message->show();
}

void TimelineTextPanel::hideMessage()
{
    m_message->hide();
}

QVector<int> TimelineTextPanel::selectedWords() const
{
    QVector<int> result;
    const QTextCursor cursor = m_view->textCursor();
    if (!cursor.hasSelection()) {
        return result;
    }
    const int from = cursor.selectionStart();
    const int to = cursor.selectionEnd();
    for (int i = 0; i < m_ranges.size(); ++i) {
        if (m_ranges.at(i).from < to && m_ranges.at(i).to > from) {
            result << i;
        }
    }
    return result;
}

int TimelineTextPanel::wordAt(int pos) const
{
    for (int i = 0; i < m_ranges.size(); ++i) {
        if (pos >= m_ranges.at(i).from && pos <= m_ranges.at(i).to) {
            return i;
        }
    }
    return -1;
}

void TimelineTextPanel::report(TextEditResult result, const QString &message)
{
    switch (result) {
    case TextEditResult::Refused:
        showMessage(message, KMessageWidget::Warning);
        break;
    case TextEditResult::SkippedMix:
        showMessage(message, KMessageWidget::Information);
        break;
    default:
        hideMessage();
        break;
    }
    refresh();
}

bool TimelineTextPanel::deleteSelection()
{
    const auto words = selectedWords();
    if (m_session && !words.isEmpty()) {
        QString message;
        const TextEditResult result = m_session->deleteWords(words, m_margin->value(), i18n("Delete words"), message);
        report(result, message);
        return result == TextEditResult::Done;
    }
    return false;
}

void TimelineTextPanel::muteSelection()
{
    const auto words = selectedWords();
    if (m_session && !words.isEmpty()) {
        QString message;
        report(m_session->muteWords(words, message), message);
    }
}

void TimelineTextPanel::bleepSelection()
{
    const auto words = selectedWords();
    if (m_session && !words.isEmpty()) {
        QString message;
        report(m_session->bleepWords(words, message), message);
    }
}

void TimelineTextPanel::showContextMenu(const QPoint &pos)
{
    const bool hasWords = !selectedWords().isEmpty();
    QMenu menu(this);
    QAction *del = menu.addAction(QIcon::fromTheme(QStringLiteral("edit-delete")), i18n("Delete"), this, &TimelineTextPanel::deleteSelection);
    QAction *mute = menu.addAction(QIcon::fromTheme(QStringLiteral("audio-volume-muted")), i18n("Mute"), this, &TimelineTextPanel::muteSelection);
    QAction *bleep = menu.addAction(i18n("Bleep"), this, &TimelineTextPanel::bleepSelection);
    del->setEnabled(hasWords);
    mute->setEnabled(hasWords);
    bleep->setEnabled(hasWords);
    menu.exec(m_view->viewport()->mapToGlobal(pos));
}

void TimelineTextPanel::chooseBleepSound()
{
    QMenu menu(this);
    QAction *builtIn = menu.addAction(i18n("Built-in Bleep"));
    builtIn->setCheckable(true);
    builtIn->setChecked(KdenliveSettings::textEditBleepSound().isEmpty());
    QAction *file = menu.addAction(i18n("Choose Sound File…"));
    if (!KdenliveSettings::textEditBleepSound().isEmpty()) {
        file->setText(i18n("Sound File: %1…", QFileInfo(KdenliveSettings::textEditBleepSound()).fileName()));
        file->setCheckable(true);
        file->setChecked(true);
    }
    QAction *chosen = menu.exec(QCursor::pos());
    if (chosen == builtIn) {
        KdenliveSettings::setTextEditBleepSound(QString());
    } else if (chosen == file) {
        const QString path = QFileDialog::getOpenFileName(this, i18n("Bleep Sound"), QString(), i18n("Audio Files (*.wav *.mp3 *.ogg *.flac *.m4a *.opus)"));
        if (!path.isEmpty()) {
            KdenliveSettings::setTextEditBleepSound(path);
        }
    }
}

bool TimelineTextPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_search && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            goToMatch(key->modifiers() & Qt::ShiftModifier ? -1 : 1);
            return true;
        }
    } else if (watched == m_view && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->modifiers() & Qt::ControlModifier) {
            const double size = m_view->document()->defaultFont().pointSizeF();
            if (key->key() == Qt::Key_Plus || key->key() == Qt::Key_Equal) {
                setFontSize(size + 1);
                KdenliveSettings::setSubtitleEditFontSize(m_view->document()->defaultFont().pointSizeF());
                return true;
            }
            if (key->key() == Qt::Key_Minus) {
                setFontSize(size - 1);
                KdenliveSettings::setSubtitleEditFontSize(m_view->document()->defaultFont().pointSizeF());
                return true;
            }
        }
        if (key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace) {
            // Same as the Delete button, which also keeps Next's place in the matches
            m_deleteMatch->click();
            return true;
        }
        if (key->matches(QKeySequence::Paste) || key->matches(QKeySequence::Cut)) {
            return true;
        }
    } else if (watched == m_view->viewport()) {
        if (event->type() == QEvent::Wheel && (static_cast<QWheelEvent *>(event)->modifiers() & Qt::ControlModifier)) {
            const int delta = static_cast<QWheelEvent *>(event)->angleDelta().y();
            if (delta != 0) {
                setFontSize(m_view->document()->defaultFont().pointSizeF() + (delta > 0 ? 1 : -1));
                KdenliveSettings::setSubtitleEditFontSize(m_view->document()->defaultFont().pointSizeF());
            }
            return true;
        }
        if (event->type() == QEvent::MouseButtonPress) {
            m_pressPos = static_cast<QMouseEvent *>(event)->position().toPoint();
        } else if (event->type() == QEvent::MouseButtonRelease) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            const QPoint pos = mouse->position().toPoint();
            if (mouse->button() == Qt::LeftButton && (pos - m_pressPos).manhattanLength() < 4) {
                const int docPos = m_view->cursorForPosition(pos).position();
                for (const auto &range : std::as_const(m_dividers)) {
                    if (docPos >= range.from && docPos <= range.to) {
                        Q_EMIT seekRequested(range.frame);
                        return false;
                    }
                }
                for (const auto &range : std::as_const(m_untranscribed)) {
                    if (docPos >= range.from && docPos <= range.to) {
                        Q_EMIT transcribeRequested();
                        return false;
                    }
                }
                const int word = wordAt(docPos);
                if (word >= 0 && m_session) {
                    Q_EMIT seekRequested(m_session->wordStartFrame(word));
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}
