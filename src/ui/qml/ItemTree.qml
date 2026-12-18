// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma Singleton

import QtQuick

// Questions about the visual item tree that QML cannot ask Qt directly
// (QQuickItem::isAncestorOf is not Q_INVOKABLE).
QtObject {
    // Whether `item` is `scope` or inside it.
    function encloses(scope: Item, item: Item): bool {
        for (let it = item; it; it = it.parent) {
            if (it === scope)
                return true;
        }
        return false;
    }
}
