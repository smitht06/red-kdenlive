/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "catch.hpp"

#include "definitions.h"
#include "timeline2/model/silencedetector.hpp"

#include <QVector>

namespace {
// 20 fps makes every value used by the spec a whole number of frames:
// 0.15 s = 3, 0.25 s = 5, 0.3 s = 6, 0.5 s = 10, 2 s = 40.
constexpr double kFps = 20.;
constexpr int16_t kLoud = 20000;
constexpr int16_t kQuiet = 0;

// Interleaved level layout used by ProjectClip::audioFrameCache:
// index = (frame * AUDIOLEVELS_POINTS_PER_FRAME + point) * channels + channel
QVector<int16_t> loudLevels(int frames, int channels)
{
    return QVector<int16_t>(frames * AUDIOLEVELS_POINTS_PER_FRAME * channels, kLoud);
}

void setQuiet(QVector<int16_t> &levels, int channels, int channel, int fromFrame, int toFrame)
{
    for (int f = fromFrame; f < toFrame; ++f) {
        for (int p = 0; p < AUDIOLEVELS_POINTS_PER_FRAME; ++p) {
            levels[(f * AUDIOLEVELS_POINTS_PER_FRAME + p) * channels + channel] = kQuiet;
        }
    }
}

void setQuietAll(QVector<int16_t> &levels, int channels, int fromFrame, int toFrame)
{
    for (int ch = 0; ch < channels; ++ch) {
        setQuiet(levels, channels, ch, fromFrame, toFrame);
    }
}

SilenceParams params(double minLength, double padding)
{
    SilenceParams p;
    p.thresholdDb = -30.;
    p.minLengthSec = minLength;
    p.paddingSec = padding;
    return p;
}
} // namespace

TEST_CASE("SD-6 all channels must be quiet", "[silence]")
{
    auto levels = loudLevels(200, 2);
    setQuiet(levels, 2, 0, 40, 60); // left quiet for 1 s, right stays loud
    const auto spans = SilenceDetector::detect(levels, 2, 0, 199, 1., kFps, params(0.5, 0.));
    REQUIRE(spans.isEmpty());
}

TEST_CASE("SD-7 short pause ignored", "[silence]")
{
    auto levels = loudLevels(200, 2);
    setQuietAll(levels, 2, 40, 46); // 0.3 s
    const auto spans = SilenceDetector::detect(levels, 2, 0, 199, 1., kFps, params(0.5, 0.));
    REQUIRE(spans.isEmpty());
}

TEST_CASE("SD-8 padding shrinks the span", "[silence]")
{
    auto levels = loudLevels(200, 2);
    setQuietAll(levels, 2, 40, 80); // 2.0 s
    const auto spans = SilenceDetector::detect(levels, 2, 0, 199, 1., kFps, params(0.5, 0.15));
    REQUIRE(spans.size() == 1);
    REQUIRE(spans.at(0).start == 43);                   // 0.15 s after the stretch begins
    REQUIRE(spans.at(0).end - spans.at(0).start == 34); // 1.7 s
}

TEST_CASE("SD-9 padding consumes the span", "[silence]")
{
    auto levels = loudLevels(200, 2);
    setQuietAll(levels, 2, 40, 50); // 0.5 s
    const auto spans = SilenceDetector::detect(levels, 2, 0, 199, 1., kFps, params(0.5, 0.25));
    REQUIRE(spans.isEmpty());
}

TEST_CASE("SD-11 silence before the in point is not reported", "[silence]")
{
    auto levels = loudLevels(200, 2);
    setQuietAll(levels, 2, 10, 50);
    const auto spans = SilenceDetector::detect(levels, 2, 60, 199, 1., kFps, params(0.5, 0.));
    REQUIRE(spans.isEmpty());
}

TEST_CASE("Spans are relative to the clip's in point", "[silence]")
{
    auto levels = loudLevels(200, 2);
    setQuietAll(levels, 2, 100, 140);
    const auto spans = SilenceDetector::detect(levels, 2, 60, 199, 1., kFps, params(0.5, 0.));
    REQUIRE(spans.size() == 1);
    REQUIRE(spans.at(0).start == 40);
    REQUIRE(spans.at(0).end == 80);
}

TEST_CASE("SD-12 double-speed clip", "[silence]")
{
    auto levels = loudLevels(200, 2);
    setQuietAll(levels, 2, 40, 80); // 2 s of source
    const auto spans = SilenceDetector::detect(levels, 2, 0, 199, 2., kFps, params(0.5, 0.));
    REQUIRE(spans.size() == 1);
    REQUIRE(spans.at(0).start == 20);
    REQUIRE(spans.at(0).end == 40); // 1 s of timeline
}

TEST_CASE("SD-27 padding in timeline time", "[silence]")
{
    auto levels = loudLevels(200, 2);
    setQuietAll(levels, 2, 40, 120); // 4 s of source = 2 s of timeline at 200%
    const auto spans = SilenceDetector::detect(levels, 2, 0, 199, 2., kFps, params(0.5, 0.15));
    REQUIRE(spans.size() == 1);
    REQUIRE(spans.at(0).start == 23);                   // 0.15 s of timeline after 20
    REQUIRE(spans.at(0).end - spans.at(0).start == 34); // 1.7 s of timeline
}

TEST_CASE("SD-13 reversed clip", "[silence]")
{
    auto levels = loudLevels(200, 2);
    setQuietAll(levels, 2, 10, 50); // near the source start
    const auto spans = SilenceDetector::detect(levels, 2, 0, 199, -1., kFps, params(0.5, 0.));
    REQUIRE(spans.size() == 1);
    REQUIRE(spans.at(0).start == 150); // near the clip end on the timeline
    REQUIRE(spans.at(0).end == 190);
}

TEST_CASE("Spans are returned in ascending order", "[silence]")
{
    auto levels = loudLevels(200, 1);
    setQuietAll(levels, 1, 10, 30);
    setQuietAll(levels, 1, 100, 130);
    const auto spans = SilenceDetector::detect(levels, 1, 0, 199, -1., kFps, params(0.5, 0.));
    REQUIRE(spans.size() == 2);
    REQUIRE(spans.at(0).start < spans.at(1).start);
}

TEST_CASE("Levels are complete only when they reach the clip's last source frame", "[silence]")
{
    // 2 channels, frames 0..9
    const QVector<int16_t> levels(10 * AUDIOLEVELS_POINTS_PER_FRAME * 2, 100);
    REQUIRE(SilenceDetector::levelsCover(levels, 2, 9));
    REQUIRE(SilenceDetector::levelsCover(levels, 2, 5));
    // A levels job still running has only stored the start of the file
    REQUIRE_FALSE(SilenceDetector::levelsCover(levels, 2, 10));
    REQUIRE_FALSE(SilenceDetector::levelsCover({}, 2, 0));
    REQUIRE_FALSE(SilenceDetector::levelsCover(levels, 0, 0));
}
