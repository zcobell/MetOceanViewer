// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma Singleton

import QtQuick

// The order in which arrow keys go through a choice group: the one rule of
// ChoiceBar and ChoiceList, which have no base in common. For this module's own
// files, though Qt lets no singleton be internal.
QtObject {
    // The enabled member of `group` that is `step` (-1 or 1) on from its current
    // one, wrapping around; -1 for none. `group` has count, currentIndex and
    // itemAt(index).
    function next(group: var, step: int): int {
        for (let offset = 1; offset < group.count; ++offset) {
            const index = (group.currentIndex + step * offset + group.count) % group.count;
            if (group.itemAt(index)?.enabled)
                return index;
        }
        return -1;
    }
}
