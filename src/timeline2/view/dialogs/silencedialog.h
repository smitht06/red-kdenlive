/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "timeline2/model/silencedetector.hpp"
#include "timeline2/model/silenceremover.hpp"
#include "ui_silencedialog_ui.h"

#include <QDialog>
#include <QElapsedTimer>
#include <QVector>

#include <functional>

class SilenceWaveform;

/** @brief What the dialog needs to know about one clip to detect and draw its silences */
struct SilenceClipInfo
{
    QString name;
    int channels;
    int sourceIn;
    int sourceOut;
    double speed;
};

/** @class SilenceDialog
    @brief Settings and live preview for silence detection on the selected clips.
    Apply stays disabled until every clip's audio levels are known. With a remover set, Apply runs it inside the dialog,
    showing its progress; Cancel then stops it.
 */
class SilenceDialog : public QDialog, public Ui::SilenceDialog_UI
{
    Q_OBJECT

public:
    SilenceDialog(const QVector<SilenceClipInfo> &clips, double fps, QWidget *parent = nullptr);
    /** @brief The cached levels of clip @p clipIndex are ready */
    void setLevels(int clipIndex, const QVector<int16_t> &levels);
    /** @brief Progress, in percent, of the levels job of clip @p clipIndex */
    void setProgress(int clipIndex, int percent);
    SilenceParams params() const;
    SilenceAction action() const;
    /** @brief The silent spans of every clip, in the order of the clips given to the constructor */
    QVector<QVector<FrameSpan>> spans() const;
    QString summaryText() const;
    bool isApplyEnabled() const;
    /** @brief Edits the timeline on Apply. It gets a progress callback taking (done, total) that returns false once the user cancelled,
     *  and returns false if it did not complete. */
    using Remover = std::function<bool(const std::function<bool(int done, int total)> &progress)>;
    void setRemover(Remover remover);
    /** @brief The remover ran to its end without being cancelled, and failed */
    bool removalFailed() const;

public Q_SLOTS:
    void accept() override;
    void reject() override;

private:
    void resetDefaults();
    /** @brief Re-run detection on every clip and refresh the preview and summary */
    void refresh();
    void showClip(int clipIndex);
    void updateProgress();
    /** @brief Locks the settings and Apply, and shows the removal progress */
    void setWorking(bool working);
    /** @brief Shows removal progress and keeps the window responsive; false once cancelled */
    bool reportRemoval(int done, int total);
    QVector<SilenceClipInfo> m_clips;
    QVector<QVector<int16_t>> m_levels;
    QVector<bool> m_ready;
    QVector<int> m_progress;
    QVector<QVector<FrameSpan>> m_spans;
    double m_fps;
    SilenceWaveform *m_waveform;
    Remover m_remover;
    bool m_working = false;
    bool m_cancelled = false;
    bool m_removalFailed = false;
    QElapsedTimer m_sinceEvents;
};
