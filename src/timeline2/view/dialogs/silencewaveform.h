/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "timeline2/model/silencedetector.hpp"

#include <QVector>
#include <QWidget>

/** @class SilenceWaveform
    @brief Peak waveform of one clip, in timeline time, with its silent spans shaded and the threshold drawn as a line.
 */
class SilenceWaveform : public QWidget
{
    Q_OBJECT

public:
    explicit SilenceWaveform(QWidget *parent = nullptr);
    /** @brief Cached levels of the clip (interleaved, 5 points per frame) and the source frames it plays.
     *  A negative @p speed plays the source backwards. */
    void setLevels(const QVector<int16_t> &levels, int channels, int sourceIn, int sourceOut, double speed);
    /** @brief Silent spans, in timeline frames from the clip start */
    void setSpans(const QVector<FrameSpan> &spans);
    void setThresholdDb(double db);
    /** @brief The widget row the threshold line is drawn on */
    int thresholdY() const;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    /** @brief Length of the clip in timeline frames */
    int timelineFrames() const;
    /** @brief Highest peak of all channels over the source frames shown in timeline frames [from, to) */
    int16_t peak(int from, int to) const;
    QVector<int16_t> m_levels;
    QVector<FrameSpan> m_spans;
    int m_channels{1};
    int m_sourceIn{0};
    int m_sourceOut{-1};
    double m_speed{1.};
    double m_thresholdDb{-30.};
};
