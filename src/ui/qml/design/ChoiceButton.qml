// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// One button of a ChoiceBar (internal to the design module): a segment of
// a SegmentedControl, a RailTab. It is a T.TabButton, so its bar keeps it
// checked while it is the current one.
//
// Only the current button is a tab stop; the others take focus from a
// click, and from the bar's arrow keys. A button keeps its tab stop while
// it has the focus (Qt refuses to drop it then), so when currentIndex is
// set from outside, the old button leaves the tab order once the focus
// leaves it. Space, Enter and a click make it
// current and emit the bar's `activated`. Disabled alone it is drawn at
// Tokens.disabledOpacity; a disabled bar dims itself whole.
T.TabButton {
    id: control

    // The bar this button is in, once the bar has taken it.
    readonly property ChoiceBar bar: T.TabBar.tabBar as ChoiceBar

    focusPolicy: control.checked || control.activeFocus ? Qt.StrongFocus : Qt.ClickFocus
    opacity: control.enabled || !control.bar || !control.bar.enabled ? 1 : Tokens.disabledOpacity

    onClicked: {
        if (control.bar)
            control.bar.activated(T.TabBar.index);
    }

    Keys.onReturnPressed: control.click()
    Keys.onEnterPressed: control.click()
}
