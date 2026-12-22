/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "editlog.hpp"

bool EditLog::record(const std::function<bool(Fun &, Fun &)> &edit)
{
    Fun undo = []() { return true; };
    Fun redo = []() { return true; };
    const bool ok = edit(undo, redo);
    m_undos->push_back(std::move(undo));
    m_redos->push_back(std::move(redo));
    return ok;
}

Fun EditLog::undo() const
{
    return [undos = m_undos]() {
        bool ok = true;
        for (auto it = undos->rbegin(); it != undos->rend(); ++it) {
            ok = (*it)() && ok;
        }
        return ok;
    };
}

Fun EditLog::redo() const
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

bool EditLog::isEmpty() const
{
    return m_undos->empty();
}
