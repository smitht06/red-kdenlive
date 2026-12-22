/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "undohelper.hpp"

#include <functional>
#include <memory>
#include <vector>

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
    /** @brief True when no edit was recorded */
    bool isEmpty() const;

private:
    std::shared_ptr<std::vector<Fun>> m_undos = std::make_shared<std::vector<Fun>>();
    std::shared_ptr<std::vector<Fun>> m_redos = std::make_shared<std::vector<Fun>>();
};
