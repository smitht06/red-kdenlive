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
                           SilenceAction action, QStringList &skippedNames, const std::function<bool(int done, int total)> &progress)
{
    // Rippling counts each span twice: once to cut it out, once to close its gap
    const int stepsPerSpan = action == SilenceAction::RippleDelete ? 2 : 1;
    int total = 0;
    for (int i = 0; i < units.size() && i < spans.size(); ++i) {
        if (units.at(i).skip == SilenceUnit::None) {
            total += stepsPerSpan * int(spans.at(i).size());
        }
    }
    total = std::max(1, total);
    int done = 0;
    const auto advance = [&](int steps) { return !progress || progress(done = std::min(total, done + steps), total); };
    EditLog log;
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
        const int unitStart = done;
        const int audioTrack = timeline->getClipTrackId(unit.audioClipId);
        const int clipEnd = position + timeline->getClipPlaytime(unit.audioClipId);
        // Removed spans as [start, end) timeline frames, latest first
        QVector<QPair<int, int>> removed;
        QVector<FrameSpan> unitSpans = spans.at(index);
        std::sort(unitSpans.begin(), unitSpans.end(), [](const FrameSpan &a, const FrameSpan &b) { return a.start > b.start; });
        for (const FrameSpan &span : std::as_const(unitSpans)) {
            const int start = std::max(position + span.start, lowest);
            const int end = std::min(position + span.end, highest);
            if (end <= start) {
                continue;
            }
            if (action == SilenceAction::AddMarkers) {
                ok = log.record([&](Fun &undo, Fun &redo) {
                    return timeline->getGuideModel()->addRangeMarker(GenTime(start, fps), GenTime(end - start, fps), i18n("Silence"),
                                                                     KdenliveSettings::default_marker_type(), undo, redo);
                });
            } else {
                // Only cut here: rippling each span on its own would move everything after it every time
                ok = log.record([&](Fun &undo, Fun &redo) {
                    return TimelineFunctions::extractZoneWithUndo(timeline, tracks, QPoint(start, end), true, -1, {}, undo, redo, false);
                });
                removed << qMakePair(start, end);
            }
            if (!ok) {
                break;
            }
            changed = true;
            if (!advance(1)) {
                ok = false;
                break;
            }
        }
        if (ok && action == SilenceAction::RippleDelete && !removed.isEmpty()) {
            const int unitLimit = unitStart + stepsPerSpan * int(spans.at(index).size());
            ok = closeGaps(timeline, audioTrack, tracks, position, clipEnd, removed, log, [&]() { return advance(done < unitLimit ? 1 : 0); });
        }
        if (!ok) {
            break;
        }
        done = std::max(done, unitStart + stepsPerSpan * int(spans.at(index).size()));
        if (!advance(0)) {
            ok = false;
            break;
        }
    }
    if (!ok) {
        log.undo()();
        return false;
    }
    if (changed) {
        pCore->pushUndo(log.undo(), log.redo(), i18n("Remove silence"));
    }
    return true;
}

bool SilenceRemover::closeGaps(const std::shared_ptr<TimelineItemModel> &timeline, int audioTrack, const QVector<int> &tracks, int clipStart, int clipEnd,
                               QVector<QPair<int, int>> removed, EditLog &log, const std::function<bool()> &step)
{
    std::sort(removed.begin(), removed.end());
    int removedTotal = 0;
    for (const auto &span : std::as_const(removed)) {
        removedTotal += span.second - span.first;
    }
    // The pieces left of the clip, earliest first
    QVector<int> pieces;
    for (int item : timeline->getItemsInRange(audioTrack, clipStart, clipEnd - 1, false)) {
        if (timeline->isClip(item)) {
            pieces << item;
        }
    }
    std::sort(pieces.begin(), pieces.end(), [&](int a, int b) { return timeline->getClipPosition(a) < timeline->getClipPosition(b); });
    // When the clip does not end in silence, its last piece moves with everything after it, so a mix with the next clip survives
    const bool lastPieceTrails = !pieces.isEmpty() && timeline->getClipPosition(pieces.last()) >= removed.last().second;
    const int spaceEnd = lastPieceTrails ? timeline->getClipPosition(pieces.last()) : clipEnd;
    int removedBefore = 0;
    int next = 0;
    for (int i = 0; i < pieces.size() - (lastPieceTrails ? 1 : 0); ++i) {
        const int piece = pieces.at(i);
        const int start = timeline->getClipPosition(piece);
        while (next < removed.size() && removed.at(next).first < start) {
            removedBefore += removed.at(next).second - removed.at(next).first;
            ++next;
        }
        if (removedBefore > 0) {
            QVector<int> members{piece};
            const int partner = timeline->getClipSplitPartner(piece);
            if (partner > -1 && tracks.contains(timeline->getClipTrackId(partner))) {
                members << partner;
            }
            for (int member : std::as_const(members)) {
                const bool moved = log.record([&](Fun &undo, Fun &redo) {
                    return timeline->requestClipMove(member, timeline->getClipTrackId(member), start - removedBefore, false, true, true, true, undo, redo) ==
                           TimelineModel::MoveSuccess;
                });
                if (!moved) {
                    return false;
                }
            }
        }
        if (!step()) {
            return false;
        }
    }
    return log.record([&](Fun &undo, Fun &redo) {
        // removeSpace reverts itself when it fails, so its undo is only kept on success
        Fun spaceUndo = []() { return true; };
        Fun spaceRedo = []() { return true; };
        if (!TimelineFunctions::removeSpace(timeline, QPoint(spaceEnd - removedTotal, spaceEnd), spaceUndo, spaceRedo, tracks, false)) {
            return false;
        }
        undo = spaceUndo;
        redo = spaceRedo;
        return true;
    });
}

bool SilenceRemover::EditLog::record(const std::function<bool(Fun &, Fun &)> &edit)
{
    Fun undo = []() { return true; };
    Fun redo = []() { return true; };
    const bool ok = edit(undo, redo);
    m_undos->push_back(std::move(undo));
    m_redos->push_back(std::move(redo));
    return ok;
}

Fun SilenceRemover::EditLog::undo() const
{
    return [undos = m_undos]() {
        bool ok = true;
        for (auto it = undos->rbegin(); it != undos->rend(); ++it) {
            ok = (*it)() && ok;
        }
        return ok;
    };
}

Fun SilenceRemover::EditLog::redo() const
{
    return [redos = m_redos]() {
        for (const Fun &redo : std::as_const(*redos)) {
            if (!redo()) {
                return false;
            }
        }
        return true;
    };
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
