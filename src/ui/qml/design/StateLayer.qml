// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A button's hover and press feedback (internal to the design module): the
// button's foreground color (its text's or icon's) laid over its fill, at
// Tokens.hoverOpacity while hovered and Tokens.pressedOpacity while
// pressed. It fills the button's background; the background sets its
// color to that foreground and its radius to its own.
Rectangle {
    id: layer

    required property T.AbstractButton button

    objectName: "stateLayer" // what the controls' tests look for
    anchors.fill: parent
    opacity: layer.button.down ? Tokens.pressedOpacity : layer.button.hovered ? Tokens.hoverOpacity : 0
}
