/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "silencedetector.hpp"
#include "undohelper.hpp"

#include <QPair>
#include <QStringList>
#include <QVector>
#include <functional>
#include <memory>
#include <unordered_set>
#include <vector>

class KActionCategory;
class KActionCollection;
class QAction;
class TimelineItemModel;

enum class SilenceAction { RippleDelete = 0, CutLeaveGaps = 1, AddMarkers = 2 };

/** @brief A clip with audio and its grouped audio/video partner, edited together */
struct SilenceUnit
{
    enum Skip { None, LockedPartner, TimeRemap, OffsetPartner };
    /** @brief The clip whose audio levels are analysed */
    int audioClipId{-1};
    /** @brief The audio clip and its split partner, if any */
    QVector<int> memberIds;
    Skip skip{None};
};

/** @brief Turns a timeline selection into silence detection units and applies the chosen action */
class SilenceRemover
{
public:
    /** @brief One unit per selected clip that has audio; a grouped A/V pair counts once.
     *  Units that cannot be edited keep their skip reason instead of being dropped. */
    static QVector<SilenceUnit> collectUnits(const std::shared_ptr<TimelineItemModel> &timeline, const std::unordered_set<int> &selection);
    /** @brief The first and last source frames used by a clip, whatever its speed */
    static QPair<int, int> sourceRange(const std::shared_ptr<TimelineItemModel> &timeline, int clipId);
    /** @brief The cached peak levels of the clip's audio stream (source audio, before effects) */
    static QVector<int16_t> levelsForClip(const std::shared_ptr<TimelineItemModel> &timeline, int clipId);
    /** @brief Number of channels in the clip's audio stream, as the cached levels are interleaved */
    static int channelsForClip(const std::shared_ptr<TimelineItemModel> &timeline, int clipId);
    /** @brief Registers the "detect_silence" action in @p category of @p collection, with no default shortcut */
    static QAction *createAction(KActionCollection *collection, KActionCategory *category);
    /** @brief Applies @p action to the silent spans of every unit, as one undo entry "Remove silence".
     *  @param spans spans[i] are the spans of units[i], in timeline frames from the clip's start
     *  @param skippedNames receives the clip names of units that were not edited
     *  Spans are clamped so they never reach into a same-track mix. Ripple and gaps only touch the units' own tracks,
     *  whether or not those tracks are active. Returns false and changes nothing if an edit fails.
     *  @param progress called as the work advances with (done, total); returning false cancels and undoes everything done so far */
    static bool apply(const std::shared_ptr<TimelineItemModel> &timeline, const QVector<SilenceUnit> &units, const QVector<QVector<FrameSpan>> &spans,
                      SilenceAction action, QStringList &skippedNames, const std::function<bool(int done, int total)> &progress = {});

private:
    /** @brief The undo and redo of many edits, kept as a list. Chaining thousands of edits into one undo function
     *  nests a closure per edit, and copying that closure overflows the stack. */
    class EditLog
    {
    public:
        /** @brief Runs @p edit with fresh undo/redo functions and keeps them, even when it fails, so undo() reverts it too */
        bool record(const std::function<bool(Fun &undo, Fun &redo)> &edit);
        /** @brief Reverts every recorded edit, latest first */
        Fun undo() const;
        /** @brief Redoes every recorded edit, earliest first */
        Fun redo() const;

    private:
        std::shared_ptr<std::vector<Fun>> m_undos = std::make_shared<std::vector<Fun>>();
        std::shared_ptr<std::vector<Fun>> m_redos = std::make_shared<std::vector<Fun>>();
    };
    /** @brief Closes the lifted @p removed spans of one clip: each remaining piece moves left once, with its partner on @p tracks,
     *  then the rest of @p tracks closes up in one move. @p step is called per piece; returning false stops. */
    static bool closeGaps(const std::shared_ptr<TimelineItemModel> &timeline, int audioTrack, const QVector<int> &tracks, int clipStart, int clipEnd,
                          QVector<QPair<int, int>> removed, EditLog &log, const std::function<bool()> &step);
};
