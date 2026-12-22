/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "silencedialog.h"

#include "kdenlivesettings.h"
#include "silencewaveform.h"

#include <KLocalizedString>

#include <QCoreApplication>
#include <QLocale>
#include <QPushButton>

#include <numeric>

SilenceDialog::SilenceDialog(const QVector<SilenceClipInfo> &clips, double fps, QWidget *parent)
    : QDialog(parent)
    , m_clips(clips)
    , m_levels(clips.size())
    , m_ready(clips.size(), false)
    , m_progress(clips.size(), 0)
    , m_spans(clips.size())
    , m_fps(fps)
    , m_waveform(new SilenceWaveform(this))
{
    setupUi(this);
    waveformLayout->addWidget(m_waveform);
    buttonBox->button(QDialogButtonBox::Ok)->setText(i18n("Apply"));

    for (const SilenceClipInfo &clip : std::as_const(m_clips)) {
        clip_picker->addItem(clip.name);
    }
    clip_picker->setVisible(m_clips.size() > 1);

    threshold->setValue(KdenliveSettings::silencethreshold());
    min_length->setValue(KdenliveSettings::silenceminlength());
    padding->setValue(KdenliveSettings::silencepadding());
    silence_action->setCurrentIndex(std::clamp(KdenliveSettings::silenceaction(), 0, silence_action->count() - 1));

    connect(threshold, &QDoubleSpinBox::valueChanged, this, &SilenceDialog::refresh);
    connect(min_length, &QDoubleSpinBox::valueChanged, this, &SilenceDialog::refresh);
    connect(padding, &QDoubleSpinBox::valueChanged, this, &SilenceDialog::refresh);
    connect(clip_picker, &QComboBox::currentIndexChanged, this, &SilenceDialog::showClip);
    connect(reset_defaults, &QPushButton::clicked, this, &SilenceDialog::resetDefaults);

    showClip(0);
    updateProgress();
    refresh();
}

void SilenceDialog::setLevels(int clipIndex, const QVector<int16_t> &levels)
{
    if (clipIndex < 0 || clipIndex >= m_clips.size()) {
        return;
    }
    m_levels[clipIndex] = levels;
    m_ready[clipIndex] = true;
    m_progress[clipIndex] = 100;
    if (clipIndex == clip_picker->currentIndex() || m_clips.size() == 1) {
        showClip(clipIndex);
    }
    updateProgress();
    refresh();
}

void SilenceDialog::setProgress(int clipIndex, int percent)
{
    if (clipIndex < 0 || clipIndex >= m_clips.size() || m_ready.at(clipIndex)) {
        return;
    }
    m_progress[clipIndex] = std::clamp(percent, 0, 100);
    updateProgress();
}

SilenceParams SilenceDialog::params() const
{
    SilenceParams result;
    result.thresholdDb = threshold->value();
    result.minLengthSec = min_length->value();
    result.paddingSec = padding->value();
    return result;
}

SilenceAction SilenceDialog::action() const
{
    return SilenceAction(silence_action->currentIndex());
}

QVector<QVector<FrameSpan>> SilenceDialog::spans() const
{
    return m_spans;
}

QString SilenceDialog::summaryText() const
{
    int count = 0;
    int frames = 0;
    for (const auto &clipSpans : m_spans) {
        count += clipSpans.size();
        for (const FrameSpan &span : clipSpans) {
            frames += span.end - span.start;
        }
    }
    const double seconds = m_fps > 0 ? frames / m_fps : 0.;
    return i18np("%1 silence, %2 s", "%1 silences, %2 s", count, QLocale().toString(seconds, 'f', 1));
}

bool SilenceDialog::isApplyEnabled() const
{
    return buttonBox->button(QDialogButtonBox::Ok)->isEnabled();
}

void SilenceDialog::accept()
{
    KdenliveSettings::setSilencethreshold(threshold->value());
    KdenliveSettings::setSilenceminlength(min_length->value());
    KdenliveSettings::setSilencepadding(padding->value());
    KdenliveSettings::setSilenceaction(silence_action->currentIndex());
    if (m_working) {
        return;
    }
    if (m_remover) {
        m_cancelled = false;
        setWorking(true);
        const bool done = m_remover([this](int done, int total) { return reportRemoval(done, total); });
        setWorking(false);
        if (m_cancelled) {
            QDialog::reject();
            return;
        }
        m_removalFailed = !done;
    }
    QDialog::accept();
}

void SilenceDialog::reject()
{
    if (m_working) {
        // The remover sees this at its next progress report, then undoes what it did
        m_cancelled = true;
        buttonBox->button(QDialogButtonBox::Cancel)->setEnabled(false);
        return;
    }
    QDialog::reject();
}

void SilenceDialog::setRemover(Remover remover)
{
    m_remover = std::move(remover);
}

bool SilenceDialog::removalFailed() const
{
    return m_removalFailed;
}

void SilenceDialog::setWorking(bool working)
{
    m_working = working;
    for (QWidget *control : {static_cast<QWidget *>(threshold), static_cast<QWidget *>(min_length), static_cast<QWidget *>(padding),
                             static_cast<QWidget *>(silence_action), static_cast<QWidget *>(clip_picker), static_cast<QWidget *>(reset_defaults)}) {
        control->setEnabled(!working);
    }
    buttonBox->button(QDialogButtonBox::Ok)->setEnabled(!working);
    buttonBox->button(QDialogButtonBox::Cancel)->setEnabled(true);
    if (working) {
        progress->setFormat(i18n("Removing silence… %p%"));
        progress->setValue(0);
        progress->setVisible(true);
        m_sinceEvents.start();
        QCoreApplication::processEvents();
    }
}

bool SilenceDialog::reportRemoval(int done, int total)
{
    progress->setValue(total > 0 ? int(qint64(done) * 100 / total) : 0);
    // Repaint and take the Cancel click a few times a second; the dialog is modal, so nothing else can edit the timeline meanwhile
    if (m_sinceEvents.elapsed() >= 50) {
        QCoreApplication::processEvents();
        m_sinceEvents.restart();
    }
    return !m_cancelled;
}

void SilenceDialog::resetDefaults()
{
    const QSignalBlocker blockThreshold(threshold);
    const QSignalBlocker blockLength(min_length);
    const QSignalBlocker blockPadding(padding);
    threshold->setValue(KdenliveSettings::self()->findItem(QStringLiteral("silencethreshold"))->getDefault().toDouble());
    min_length->setValue(KdenliveSettings::self()->findItem(QStringLiteral("silenceminlength"))->getDefault().toDouble());
    padding->setValue(KdenliveSettings::self()->findItem(QStringLiteral("silencepadding"))->getDefault().toDouble());
    silence_action->setCurrentIndex(KdenliveSettings::self()->findItem(QStringLiteral("silenceaction"))->getDefault().toInt());
    refresh();
}

void SilenceDialog::refresh()
{
    const SilenceParams current = params();
    for (int i = 0; i < m_clips.size(); ++i) {
        const SilenceClipInfo &clip = m_clips.at(i);
        m_spans[i] = m_ready.at(i) ? SilenceDetector::detect(m_levels.at(i), clip.channels, clip.sourceIn, clip.sourceOut, clip.speed, m_fps, current)
                                   : QVector<FrameSpan>();
    }
    m_waveform->setThresholdDb(current.thresholdDb);
    const int shown = std::max(0, clip_picker->currentIndex());
    if (shown < m_spans.size()) {
        m_waveform->setSpans(m_spans.at(shown));
    }
    summary->setText(summaryText());
}

void SilenceDialog::showClip(int clipIndex)
{
    if (clipIndex < 0 || clipIndex >= m_clips.size()) {
        return;
    }
    const SilenceClipInfo &clip = m_clips.at(clipIndex);
    m_waveform->setLevels(m_levels.at(clipIndex), clip.channels, clip.sourceIn, clip.sourceOut, clip.speed);
    m_waveform->setSpans(m_spans.at(clipIndex));
}

void SilenceDialog::updateProgress()
{
    if (m_working) {
        return;
    }
    const bool allReady = std::all_of(m_ready.cbegin(), m_ready.cend(), [](bool ready) { return ready; });
    buttonBox->button(QDialogButtonBox::Ok)->setEnabled(allReady && !m_clips.isEmpty());
    progress->setVisible(!allReady);
    if (!m_clips.isEmpty()) {
        progress->setValue(std::accumulate(m_progress.cbegin(), m_progress.cend(), 0) / int(m_clips.size()));
    }
}
