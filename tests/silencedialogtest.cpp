/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "catch.hpp"

#include "kdenlivesettings.h"
#include "timeline2/view/dialogs/silencedialog.h"
#include "timeline2/view/dialogs/silencewaveform.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>

#include <QImage>
#include <QPixmap>
#include <QVector>

namespace {
// SD-16 saves the settings: keep them out of the user's real kdenliverc. Runs before main(), so before KdenliveSettings exists.
const bool kTestPaths = [] {
    QStandardPaths::setTestModeEnabled(true);
    return true;
}();

constexpr int kFrames = 100;
constexpr int kPoints = 5;

// A logical-pixel view of the widget, so the checks hold on HiDPI screens too
struct Image
{
    QImage image;
    QColor pixelColor(QPoint point) const { return image.pixelColor(point * image.devicePixelRatio()); }
};

Image render(SilenceWaveform &widget)
{
    widget.resize(400, 100);
    return {widget.grab().toImage()};
}

void quietClip(SilenceWaveform &widget)
{
    widget.setLevels(QVector<int16_t>(kFrames * kPoints, 0), 1, 0, kFrames - 1, 1.);
}
} // namespace

TEST_CASE("SD-18 waveform shades the silent spans", "[silence]")
{
    SilenceWaveform widget;
    quietClip(widget);
    widget.setThresholdDb(-30.);
    // 100 frames over 400 px: frames 25..50 cover x 100..200
    const QPoint inside(150, 10);
    const QPoint outside(300, 10);
    const Image plain = render(widget);
    REQUIRE(plain.pixelColor(inside) == plain.pixelColor(outside));

    widget.setSpans({{25, 50}});
    const Image shaded = render(widget);
    REQUIRE(shaded.pixelColor(inside) != shaded.pixelColor(outside));
    REQUIRE(shaded.pixelColor(outside) == plain.pixelColor(outside));

    // Updating the spans moves the shading without anything else
    widget.setSpans({{70, 80}});
    const Image moved = render(widget);
    REQUIRE(moved.pixelColor(inside) == moved.pixelColor(QPoint(50, 10)));
    REQUIRE(moved.pixelColor(QPoint(300, 10)) != moved.pixelColor(inside));
}

TEST_CASE("SD-18 threshold line moves with the threshold", "[silence]")
{
    SilenceWaveform widget;
    quietClip(widget);
    widget.resize(400, 100);
    widget.setThresholdDb(-30.);
    const int at30 = widget.thresholdY();
    widget.setThresholdDb(-20.);
    const int at20 = widget.thresholdY();
    REQUIRE(at20 < at30);
    REQUIRE(at30 < 100);
    REQUIRE(at20 >= 0);
}

TEST_CASE("Waveform draws loud frames as bars", "[silence]")
{
    SilenceWaveform widget;
    QVector<int16_t> levels(kFrames * kPoints, 0);
    // Frames 0..49 loud (full scale), 50..99 quiet
    for (int i = 0; i < 50 * kPoints; ++i) {
        levels[i] = 32767;
    }
    widget.setLevels(levels, 1, 0, kFrames - 1, 1.);
    widget.setThresholdDb(-30.);
    const Image image = render(widget);
    REQUIRE(image.pixelColor(QPoint(100, 50)) != image.pixelColor(QPoint(300, 50)));
}

namespace {
// Puts the four remembered settings back to their defaults when a test ends
struct SettingsGuard
{
    SettingsGuard() { reset(); }
    ~SettingsGuard() { reset(); }
    static void reset()
    {
        KdenliveSettings::setSilencethreshold(-30.);
        KdenliveSettings::setSilenceminlength(0.3);
        KdenliveSettings::setSilencepadding(0.15);
        KdenliveSettings::setSilenceaction(0);
        KdenliveSettings::self()->save();
    }
};

struct Controls
{
    explicit Controls(SilenceDialog &dialog)
        : threshold(dialog.findChild<QDoubleSpinBox *>(QStringLiteral("threshold")))
        , minLength(dialog.findChild<QDoubleSpinBox *>(QStringLiteral("min_length")))
        , padding(dialog.findChild<QDoubleSpinBox *>(QStringLiteral("padding")))
        , action(dialog.findChild<QComboBox *>(QStringLiteral("silence_action")))
        , clipPicker(dialog.findChild<QComboBox *>(QStringLiteral("clip_picker")))
        , reset(dialog.findChild<QPushButton *>(QStringLiteral("reset_defaults")))
        , progress(dialog.findChild<QProgressBar *>(QStringLiteral("progress")))
        , waveform(dialog.findChild<SilenceWaveform *>())
    {
        REQUIRE(threshold);
        REQUIRE(minLength);
        REQUIRE(padding);
        REQUIRE(action);
        REQUIRE(clipPicker);
        REQUIRE(reset);
        REQUIRE(progress);
        REQUIRE(waveform);
    }
    QDoubleSpinBox *threshold;
    QDoubleSpinBox *minLength;
    QDoubleSpinBox *padding;
    QComboBox *action;
    QComboBox *clipPicker;
    QPushButton *reset;
    QProgressBar *progress;
    SilenceWaveform *waveform;
};

constexpr double kDialogFps = 20.;

SilenceClipInfo clipInfo(const QString &name)
{
    return {name, 1, 0, kFrames - 1, 1.};
}

// Frames [silentFrom, silentTo) quiet, the rest loud
QVector<int16_t> levelsWithSilence(int silentFrom, int silentTo)
{
    QVector<int16_t> levels(kFrames * kPoints, 20000);
    for (int i = silentFrom * kPoints; i < silentTo * kPoints; ++i) {
        levels[i] = 0;
    }
    return levels;
}

void requireDefaults(const Controls &c)
{
    REQUIRE(c.threshold->value() == Approx(-30.));
    REQUIRE(c.minLength->value() == Approx(0.3));
    REQUIRE(c.padding->value() == Approx(0.15));
    REQUIRE(c.action->currentIndex() == int(SilenceAction::RippleDelete));
}
} // namespace

TEST_CASE("SD-15 first use shows the defaults", "[silence]")
{
    SettingsGuard guard;
    SilenceDialog dialog({clipInfo(QStringLiteral("a"))}, kDialogFps, nullptr);
    Controls c(dialog);
    requireDefaults(c);
    REQUIRE(dialog.action() == SilenceAction::RippleDelete);
    REQUIRE(dialog.params().thresholdDb == Approx(-30.));
    REQUIRE(dialog.params().minLengthSec == Approx(0.3));
    REQUIRE(dialog.params().paddingSec == Approx(0.15));
    // One clip: no picker
    REQUIRE(c.clipPicker->isHidden());
}

TEST_CASE("SD-16 applied values are remembered", "[silence]")
{
    REQUIRE(kTestPaths);
    REQUIRE(QStandardPaths::isTestModeEnabled());
    SettingsGuard guard;
    {
        SilenceDialog dialog({clipInfo(QStringLiteral("a"))}, kDialogFps, nullptr);
        Controls c(dialog);
        c.threshold->setValue(-35.);
        c.minLength->setValue(1.0);
        c.padding->setValue(0.2);
        c.action->setCurrentIndex(int(SilenceAction::AddMarkers));
        dialog.setLevels(0, levelsWithSilence(0, 0));
        dialog.accept();
    }
    KdenliveSettings::self()->save();
    KdenliveSettings::self()->load();
    SilenceDialog dialog({clipInfo(QStringLiteral("a"))}, kDialogFps, nullptr);
    Controls c(dialog);
    REQUIRE(c.threshold->value() == Approx(-35.));
    REQUIRE(c.minLength->value() == Approx(1.0));
    REQUIRE(c.padding->value() == Approx(0.2));
    REQUIRE(c.action->currentIndex() == int(SilenceAction::AddMarkers));
    REQUIRE(dialog.action() == SilenceAction::AddMarkers);
}

TEST_CASE("SD-16 cancelled values are not remembered", "[silence]")
{
    SettingsGuard guard;
    {
        SilenceDialog dialog({clipInfo(QStringLiteral("a"))}, kDialogFps, nullptr);
        Controls c(dialog);
        c.threshold->setValue(-50.);
        dialog.reject();
    }
    SilenceDialog dialog({clipInfo(QStringLiteral("a"))}, kDialogFps, nullptr);
    Controls c(dialog);
    REQUIRE(c.threshold->value() == Approx(-30.));
}

TEST_CASE("SD-17 reset to defaults", "[silence]")
{
    SettingsGuard guard;
    SilenceDialog dialog({clipInfo(QStringLiteral("a"))}, kDialogFps, nullptr);
    Controls c(dialog);
    c.threshold->setValue(-45.);
    c.minLength->setValue(2.);
    c.padding->setValue(0.5);
    c.action->setCurrentIndex(int(SilenceAction::CutLeaveGaps));
    c.reset->click();
    requireDefaults(c);
}

TEST_CASE("SD-18 changing a control updates spans and summary at once", "[silence]")
{
    SettingsGuard guard;
    SilenceDialog dialog({clipInfo(QStringLiteral("a"))}, kDialogFps, nullptr);
    Controls c(dialog);
    // Frames 20..60 quiet: 2 s at 20 fps
    dialog.setLevels(0, levelsWithSilence(20, 60));
    c.padding->setValue(0.);
    REQUIRE(dialog.spans().size() == 1);
    REQUIRE(dialog.spans().at(0).size() == 1);
    REQUIRE(dialog.spans().at(0).at(0).start == 20);
    REQUIRE(dialog.spans().at(0).at(0).end == 60);
    REQUIRE(dialog.summaryText() == i18np("%1 silence, %2 s", "%1 silences, %2 s", 1, QLocale().toString(2., 'f', 1)));
    // A minimum length longer than the silence removes it
    c.minLength->setValue(3.);
    REQUIRE(dialog.spans().at(0).isEmpty());
    REQUIRE(dialog.summaryText() == i18np("%1 silence, %2 s", "%1 silences, %2 s", 0, QLocale().toString(0., 'f', 1)));
}

TEST_CASE("SD-19 clip picker shows the picked clip, summary totals all", "[silence]")
{
    SettingsGuard guard;
    SilenceDialog dialog({clipInfo(QStringLiteral("a")), clipInfo(QStringLiteral("b")), clipInfo(QStringLiteral("c"))}, kDialogFps, nullptr);
    Controls c(dialog);
    REQUIRE_FALSE(c.clipPicker->isHidden());
    REQUIRE(c.clipPicker->count() == 3);
    REQUIRE(c.clipPicker->itemText(1) == QStringLiteral("b"));
    dialog.setLevels(0, levelsWithSilence(0, 0));
    dialog.setLevels(1, levelsWithSilence(0, 100));
    dialog.setLevels(2, levelsWithSilence(20, 60));
    c.padding->setValue(0.);
    // Clip a is loud everywhere: the waveform shows a bar at x 100
    const Image first = render(*c.waveform);
    c.clipPicker->setCurrentIndex(1);
    const Image second = render(*c.waveform);
    // Clip b is silent everywhere: no bar, and the whole clip is shaded
    REQUIRE(first.pixelColor(QPoint(100, 90)) != second.pixelColor(QPoint(100, 90)));
    REQUIRE(second.pixelColor(QPoint(100, 10)) == second.pixelColor(QPoint(300, 10)));
    REQUIRE(second.pixelColor(QPoint(100, 10)) != first.pixelColor(QPoint(100, 10)));
    // b: 100 frames = 5 s, c: 40 frames = 2 s
    REQUIRE(dialog.summaryText() == i18np("%1 silence, %2 s", "%1 silences, %2 s", 2, QLocale().toString(7., 'f', 1)));
}

TEST_CASE("SD-20 Apply waits for every clip's levels", "[silence]")
{
    SettingsGuard guard;
    SilenceDialog dialog({clipInfo(QStringLiteral("a")), clipInfo(QStringLiteral("b"))}, kDialogFps, nullptr);
    Controls c(dialog);
    REQUIRE_FALSE(dialog.isApplyEnabled());
    REQUIRE_FALSE(c.progress->isHidden());
    // No detection on missing levels
    REQUIRE(dialog.spans().at(0).isEmpty());
    dialog.setProgress(0, 50);
    REQUIRE(c.progress->value() == 25);
    dialog.setLevels(0, levelsWithSilence(20, 60));
    REQUIRE_FALSE(dialog.isApplyEnabled());
    REQUIRE_FALSE(c.progress->isHidden());
    dialog.setLevels(1, levelsWithSilence(20, 60));
    REQUIRE(dialog.isApplyEnabled());
    REQUIRE(c.progress->isHidden());
    REQUIRE(dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->isEnabled());
}

TEST_CASE("Apply removes the silence inside the dialog and shows its progress", "[silence]")
{
    SettingsGuard guard;
    SilenceDialog dialog({clipInfo(QStringLiteral("a"))}, kDialogFps, nullptr);
    Controls c(dialog);
    dialog.setLevels(0, levelsWithSilence(20, 60));
    bool ran = false;
    dialog.setRemover([&](const std::function<bool(int, int)> &progress) {
        ran = true;
        // While it works: progress shown, settings and Apply locked, Cancel still available
        REQUIRE_FALSE(c.progress->isHidden());
        REQUIRE(c.progress->format().startsWith(QStringLiteral("Removing silence")));
        REQUIRE_FALSE(dialog.isApplyEnabled());
        REQUIRE_FALSE(dialog.threshold->isEnabled());
        REQUIRE(dialog.buttonBox->button(QDialogButtonBox::Cancel)->isEnabled());
        REQUIRE(progress(1, 4));
        REQUIRE(c.progress->value() == 25);
        REQUIRE(progress(4, 4));
        REQUIRE(c.progress->value() == 100);
        return true;
    });
    dialog.accept();
    REQUIRE(ran);
    REQUIRE(dialog.result() == QDialog::Accepted);
    REQUIRE_FALSE(dialog.removalFailed());
}

TEST_CASE("Cancel while removing stops the removal and closes the dialog", "[silence]")
{
    SettingsGuard guard;
    SilenceDialog dialog({clipInfo(QStringLiteral("a"))}, kDialogFps, nullptr);
    dialog.setLevels(0, levelsWithSilence(20, 60));
    bool stopped = false;
    dialog.setRemover([&](const std::function<bool(int, int)> &progress) {
        REQUIRE(progress(1, 4));
        dialog.reject();
        stopped = !progress(2, 4);
        return false;
    });
    dialog.accept();
    REQUIRE(stopped);
    REQUIRE(dialog.result() == QDialog::Rejected);
    REQUIRE_FALSE(dialog.removalFailed());
}

TEST_CASE("A failed removal closes the dialog and reports the failure", "[silence]")
{
    SettingsGuard guard;
    SilenceDialog dialog({clipInfo(QStringLiteral("a"))}, kDialogFps, nullptr);
    dialog.setLevels(0, levelsWithSilence(20, 60));
    dialog.setRemover([](const std::function<bool(int, int)> &) { return false; });
    dialog.accept();
    REQUIRE(dialog.result() == QDialog::Accepted);
    REQUIRE(dialog.removalFailed());
}
