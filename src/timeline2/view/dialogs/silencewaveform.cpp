/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "silencewaveform.h"

#include "definitions.h"

#include <QPainter>

#include <algorithm>
#include <cmath>

SilenceWaveform::SilenceWaveform(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(60);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void SilenceWaveform::setLevels(const QVector<int16_t> &levels, int channels, int sourceIn, int sourceOut, double speed)
{
    m_levels = levels;
    m_channels = std::max(1, channels);
    m_sourceIn = sourceIn;
    m_sourceOut = sourceOut;
    m_speed = qFuzzyIsNull(speed) ? 1. : speed;
    update();
}

void SilenceWaveform::setSpans(const QVector<FrameSpan> &spans)
{
    m_spans = spans;
    update();
}

void SilenceWaveform::setThresholdDb(double db)
{
    m_thresholdDb = db;
    update();
}

int SilenceWaveform::thresholdY() const
{
    const double linear = std::clamp(std::pow(10., m_thresholdDb / 20.), 0., 1.);
    return std::clamp(int(std::lround((1. - linear) * (height() - 1))), 0, height() - 1);
}

QSize SilenceWaveform::sizeHint() const
{
    return {400, 100};
}

int SilenceWaveform::timelineFrames() const
{
    const int sourceFrames = m_sourceOut - m_sourceIn + 1;
    return sourceFrames <= 0 ? 0 : std::max(1, int(std::lround(sourceFrames / std::abs(m_speed))));
}

int16_t SilenceWaveform::peak(int from, int to) const
{
    const int pointsPerFrame = AUDIOLEVELS_POINTS_PER_FRAME * m_channels;
    const double factor = std::abs(m_speed);
    // Source frames covered by timeline frames [from, to)
    int first = int(std::floor(from * factor));
    int last = std::max(first, int(std::ceil(to * factor)) - 1);
    if (m_speed < 0) {
        std::tie(first, last) = std::make_pair(m_sourceOut - last, m_sourceOut - first);
    } else {
        first += m_sourceIn;
        last += m_sourceIn;
    }
    first = std::max(first, m_sourceIn);
    last = std::min(last, m_sourceOut);
    int16_t result = 0;
    for (int frame = first; frame <= last; ++frame) {
        const int begin = frame * pointsPerFrame;
        const int end = std::min(int(m_levels.size()), begin + pointsPerFrame);
        for (int i = std::max(0, begin); i < end; ++i) {
            result = std::max(result, int16_t(std::abs(m_levels.at(i))));
        }
    }
    return result;
}

void SilenceWaveform::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const QRect area = rect();
    painter.fillRect(area, palette().base());
    const int frames = timelineFrames();
    if (frames <= 0 || area.width() <= 0) {
        return;
    }
    const double frameWidth = double(area.width()) / frames;

    // Silent spans
    QColor shade = palette().highlight().color();
    shade.setAlphaF(0.4);
    for (const FrameSpan &span : std::as_const(m_spans)) {
        const int x1 = int(std::lround(span.start * frameWidth));
        const int x2 = int(std::lround(span.end * frameWidth));
        painter.fillRect(QRect(x1, 0, std::max(1, x2 - x1), area.height()), shade);
    }

    // Peak bars, one per pixel column, rising from the bottom
    if (!m_levels.isEmpty()) {
        painter.setPen(palette().text().color());
        for (int x = 0; x < area.width(); ++x) {
            const int from = int(std::floor(x / frameWidth));
            const int to = std::max(from + 1, int(std::floor((x + 1) / frameWidth)));
            const int value = peak(from, std::min(to, frames));
            const int barHeight = int(std::lround(value / 32767. * (area.height() - 1)));
            if (barHeight > 0) {
                painter.drawLine(x, area.height() - 1, x, area.height() - 1 - barHeight);
            }
        }
    }

    // Threshold
    QPen thresholdPen(palette().link().color());
    thresholdPen.setStyle(Qt::DashLine);
    painter.setPen(thresholdPen);
    const int y = thresholdY();
    painter.drawLine(0, y, area.width(), y);
}
