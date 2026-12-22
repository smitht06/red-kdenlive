/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "silenceremover.hpp"

#include "bin/model/markerlistmodel.hpp"
#include "bin/projectclip.h"
#include "bin/projectitemmodel.h"
#include "core.h"
#include "kdenlivesettings.h"
#include "lib/audio/audioStreamInfo.h"
#include "timeline2/model/clipmodel.hpp"
#include "timeline2/model/timelinefunctions.hpp"
#include "timeline2/model/timelineitemmodel.hpp"
#include "timeline2/model/trackmodel.hpp"

#include <KActionCategory>
#include <KActionCollection>
#include <KLocalizedString>

#include <QAction>
#include <QIcon>

#include <algorithm>
#include <cmath>
#include <numeric>

QVector<SilenceUnit> SilenceRemover::collectUnits(const std::shared_ptr<TimelineItemModel> &timeline, const std::unordered_set<int> &selection)
{
    QVector<SilenceUnit> units;
    std::unordered_set<int> seenAudio;
    for (int id : selection) {
        if (!timeline->isClip(id)) {
            continue;
        }
        int audioId = -1;
        if (timeline->getClipPtr(id)->isAudioOnly()) {
            audioId = id;
        } else {
            const int partner = timeline->getClipSplitPartner(id);
            if (partner > -1 && timeline->getClipPtr(partner)->isAudioOnly()) {
                audioId = partner;
            }
        }
        if (audioId < 0 || seenAudio.count(audioId) > 0) {
            continue;
        }
        seenAudio.insert(audioId);

        SilenceUnit unit;
        unit.audioClipId = audioId;
        unit.memberIds << audioId;
        const int partner = timeline->getClipSplitPartner(audioId);
        if (partner > -1) {
            unit.memberIds << partner;
        }
        for (int member : std::as_const(unit.memberIds)) {
            if (timeline->getClipPtr(member)->hasTimeRemap()) {
                unit.skip = SilenceUnit::TimeRemap;
                break;
            }
        }
        if (unit.skip == SilenceUnit::None) {
            for (int member : std::as_const(unit.memberIds)) {
                if (timeline->getTrackById_const(timeline->getClipTrackId(member))->isLocked()) {
                    unit.skip = SilenceUnit::LockedPartner;
                    break;
                }
            }
        }
        if (unit.skip == SilenceUnit::None && partner > -1) {
            if (timeline->getClipPosition(partner) != timeline->getClipPosition(audioId) ||
                timeline->getClipPlaytime(partner) != timeline->getClipPlaytime(audioId)) {
                unit.skip = SilenceUnit::OffsetPartner;
            }
        }
        units << unit;
    }
    return units;
}

QPair<int, int> SilenceRemover::sourceRange(const std::shared_ptr<TimelineItemModel> &timeline, int clipId)
{
    const auto clip = timeline->getClipPtr(clipId);
    const double speed = std::abs(clip->getSpeed());
    // Clip in/out are in warped frames: source frame = warped frame * |speed|
    const int first = int(std::lround(clip->getIn() * speed));
    const int last = int(std::lround((clip->getOut() + 1) * speed)) - 1;
    if (clip->getSpeed() >= 0) {
        return {first, last};
    }
    // A reversed clip reads the source from its end
    const int length = int(pCore->projectItemModel()->getClipByBinID(clip->binId())->frameDuration());
    return {length - 1 - last, length - 1 - first};
}

QVector<int16_t> SilenceRemover::levelsForClip(const std::shared_ptr<TimelineItemModel> &timeline, int clipId)
{
    const auto clip = timeline->getClipPtr(clipId);
    return pCore->projectItemModel()->getAudioLevelsByBinID(clip->binId(), clip->audioStream());
}

bool SilenceRemover::apply(const std::shared_ptr<TimelineItemModel> &timeline, const QVector<SilenceUnit> &units, const QVector<QVector<FrameSpan>> &spans,
                           SilenceAction action, QStringList &skippedNames)
{
    Fun undo = []() { return true; };
    Fun redo = []() { return true; };
    const double fps = pCore->getCurrentFps();

    // Edit the latest clips first so earlier positions stay valid while rippling
    QVector<int> order(units.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(),
              [&](int a, int b) { return timeline->getClipPosition(units.at(a).audioClipId) > timeline->getClipPosition(units.at(b).audioClipId); });

    bool ok = true;
    bool changed = false;
    for (int index : std::as_const(order)) {
        const SilenceUnit &unit = units.at(index);
        if (unit.skip != SilenceUnit::None) {
            skippedNames << timeline->getClipName(unit.audioClipId);
            continue;
        }
        if (index >= spans.size()) {
            continue;
        }
        const int position = timeline->getClipPosition(unit.audioClipId);
        // Allowed range: the clip minus any same-track mix at its start or end, on every member track.
        // liftZone deletes a whole clip when a cut lands on its mix (start: cut <= mix end - offset;
        // end: cut >= mix start), so each bound keeps at least one frame clear of the mix.
        int lowest = position;
        int highest = position + timeline->getClipPlaytime(unit.audioClipId);
        QVector<int> tracks;
        for (int member : std::as_const(unit.memberIds)) {
            const int trackId = timeline->getClipTrackId(member);
            tracks << trackId;
            const auto mixes = timeline->getTrackById_const(trackId)->getMixInfo(member);
            if (mixes.first.firstClipId > -1) {
                const int mixEnd = mixes.first.firstClipInOut.second;
                lowest = std::max({lowest, mixEnd, mixEnd - mixes.first.mixOffset + 1});
            }
            if (mixes.second.secondClipId > -1) {
                highest = std::min(highest, mixes.second.secondClipInOut.first - 1);
            }
        }
        QVector<FrameSpan> unitSpans = spans.at(index);
        std::sort(unitSpans.begin(), unitSpans.end(), [](const FrameSpan &a, const FrameSpan &b) { return a.start > b.start; });
        for (const FrameSpan &span : std::as_const(unitSpans)) {
            const int start = std::max(position + span.start, lowest);
            const int end = std::min(position + span.end, highest);
            if (end <= start) {
                continue;
            }
            if (action == SilenceAction::AddMarkers) {
                ok = timeline->getGuideModel()->addRangeMarker(GenTime(start, fps), GenTime(end - start, fps), i18n("Silence"),
                                                               KdenliveSettings::default_marker_type(), undo, redo);
            } else {
                ok = TimelineFunctions::extractZoneWithUndo(timeline, tracks, QPoint(start, end), action == SilenceAction::CutLeaveGaps, -1, {}, undo, redo,
                                                            false);
            }
            if (!ok) {
                break;
            }
            changed = true;
        }
        if (!ok) {
            break;
        }
    }
    if (!ok) {
        undo();
        return false;
    }
    if (changed) {
        pCore->pushUndo(undo, redo, i18n("Remove silence"));
    }
    return true;
}

int SilenceRemover::channelsForClip(const std::shared_ptr<TimelineItemModel> &timeline, int clipId)
{
    const auto clip = timeline->getClipPtr(clipId);
    const auto binClip = pCore->projectItemModel()->getClipByBinID(clip->binId());
    if (!binClip || !binClip->audioInfo()) {
        return 0;
    }
    return binClip->audioInfo()->channelsForStream(clip->audioStream());
}

QAction *SilenceRemover::createAction(KActionCollection *collection, KActionCategory *category)
{
    auto *action = new QAction(QIcon::fromTheme(QStringLiteral("audio-volume-muted")), i18n("Detect Silence…"), collection->parent());
    action->setToolTip(i18n("Find silent parts of the selected clips and remove or mark them"));
    if (category) {
        category->addAction(QStringLiteral("detect_silence"), action);
    } else {
        collection->addAction(QStringLiteral("detect_silence"), action);
    }
    action->setEnabled(false);
    return action;
}
