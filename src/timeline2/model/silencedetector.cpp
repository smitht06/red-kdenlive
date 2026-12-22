/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "silencedetector.hpp"
#include "definitions.h"

#include <algorithm>
#include <cmath>
#include <limits>

QVector<FrameSpan> SilenceDetector::detect(const QVector<int16_t> &levels, int channels, int sourceIn, int sourceOut, double speed, double fps,
                                           const SilenceParams &params)
{
    QVector<FrameSpan> spans;
    const double absSpeed = std::abs(speed);
    if (channels <= 0 || levels.isEmpty() || absSpeed <= 0. || fps <= 0.) {
        return spans;
    }
    const int pointsPerFrame = AUDIOLEVELS_POINTS_PER_FRAME * channels;
    const int frameCount = int(levels.size() / pointsPerFrame);
    sourceIn = std::max(0, sourceIn);
    sourceOut = std::min(sourceOut, frameCount - 1);
    if (sourceOut < sourceIn) {
        return spans;
    }

    const double threshold = std::numeric_limits<int16_t>::max() * std::pow(10., params.thresholdDb / 20.);
    auto isSilent = [&](int frame) {
        const int16_t *values = levels.constData() + qsizetype(frame) * pointsPerFrame;
        return std::all_of(values, values + pointsPerFrame, [threshold](int16_t v) { return std::abs(int(v)) < threshold; });
    };

    const int minFrames = int(std::lround(params.minLengthSec * fps));
    const int padFrames = int(std::lround(params.paddingSec * fps));
    const bool reverse = speed < 0;

    // Converts a run of silent source frames [s0, s1) into a padded span of timeline frames
    auto addRun = [&](int s0, int s1) {
        double t0, t1;
        if (reverse) {
            t0 = (sourceOut + 1 - s1) / absSpeed;
            t1 = (sourceOut + 1 - s0) / absSpeed;
        } else {
            t0 = (s0 - sourceIn) / absSpeed;
            t1 = (s1 - sourceIn) / absSpeed;
        }
        // Round inwards so a span never reaches into sound
        int start = int(std::ceil(t0 - 1e-9));
        int end = int(std::floor(t1 + 1e-9));
        if (end - start < minFrames) {
            return;
        }
        start += padFrames;
        end -= padFrames;
        if (end > start) {
            spans.append({start, end});
        }
    };

    int runStart = -1;
    for (int frame = sourceIn; frame <= sourceOut; ++frame) {
        if (isSilent(frame)) {
            if (runStart < 0) {
                runStart = frame;
            }
        } else if (runStart >= 0) {
            addRun(runStart, frame);
            runStart = -1;
        }
    }
    if (runStart >= 0) {
        addRun(runStart, sourceOut + 1);
    }

    std::sort(spans.begin(), spans.end(), [](const FrameSpan &a, const FrameSpan &b) { return a.start < b.start; });
    return spans;
}

bool SilenceDetector::levelsCover(const QVector<int16_t> &levels, int channels, int sourceOut)
{
    return channels > 0 && !levels.isEmpty() && qint64(levels.size()) >= (qint64(sourceOut) + 1) * AUDIOLEVELS_POINTS_PER_FRAME * channels;
}
