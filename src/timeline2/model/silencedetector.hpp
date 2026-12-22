/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include <QVector>
#include <cstdint>

/** @brief Parameters of the silence detection, in dBFS and seconds of timeline time */
struct SilenceParams
{
    double thresholdDb{-30.};
    double minLengthSec{0.3};
    double paddingSec{0.15};
};

/** @brief A half-open range [start, end) of timeline frames, relative to the clip's start */
struct FrameSpan
{
    int start;
    int end;
};

/** @brief Finds silent spans in the cached peak levels of a clip */
class SilenceDetector
{
public:
    /** @brief Returns the silent spans of a clip, in ascending timeline order
     *  @param levels the clip's peak levels as returned by ProjectClip::audioFrameCache:
     *         index = (sourceFrame * AUDIOLEVELS_POINTS_PER_FRAME + point) * channels + channel
     *  @param channels number of interleaved channels in @p levels
     *  @param sourceIn first source frame used by the clip
     *  @param sourceOut last source frame used by the clip (inclusive)
     *  @param speed clip speed, negative when the clip plays in reverse
     *  @param fps project frame rate, used to convert seconds to frames
     *  @param params threshold, minimum silence length and padding
     *
     *  A frame is silent only when every point of every channel is below the threshold.
     *  Minimum length and padding are applied in timeline frames.
     */
    static QVector<FrameSpan> detect(const QVector<int16_t> &levels, int channels, int sourceIn, int sourceOut, double speed, double fps,
                                     const SilenceParams &params);
    /** @brief The levels reach source frame @p sourceOut. A levels job stores partial levels while it runs, so shorter levels are not final. */
    static bool levelsCover(const QVector<int16_t> &levels, int channels, int sourceOut);
};
