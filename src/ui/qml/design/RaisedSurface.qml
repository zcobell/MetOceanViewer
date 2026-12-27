// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects

// A raised surface: a rounded face with an outline, casting the shadow of an
// elevation token. The background of Card, Toast, ModalHost, Menu and
// PickerField's list, whose background it fills, and of what stands over a
// chart (ReadoutCard, ZoomPill). Every surface laid over the map has one: it
// takes each press, wheel and pinch that reaches it past its controls, so the
// map under it does not zoom (StationMap.qml keeps the map from panning under it). One
// that lets them through is not enabled.
Item {
    id: surface

    // Tokens.elevationCard or Tokens.elevationMenu.
    required property Elevation elevation
    // The face's fill: Tokens.surface for what may be frosted (a card, a
    // toast), Tokens.surfaceSolid for what stays solid (menus, dialogs).
    property color color: Tokens.surface
    property real radius: Tokens.radiusLarge

    // Computed for a rounded rectangle, with no texture to blur: a surface may
    // change its size on every frame (docs/gui-design.md §6.7). It is dark under
    // the face too: once G8 makes the face translucent, it would show through.
    RectangularShadow {
        id: shadow

        anchors.fill: parent
        radius: surface.radius
        color: surface.elevation.color
        blur: surface.elevation.blur
        offset: Qt.vector2d(0, surface.elevation.verticalOffset)
        // Qt 6.11.3 gives the item that draws it no parent, so nobody deletes it.
        Component.onCompleted: Ownership.adopt(shadow.material, shadow)
    }

    // A touchpad's pinch, likewise.
    PinchStop {
        anchors.fill: parent
    }

    // Behind the controls, which take their own events first: a press
    // (kept: an item asking for the grab is refused) and a wheel, taken so
    // they never reach the map. A press the control itself takes (a Pane,
    // a Popup) does not reach this; the map's DragHandlers take no drag
    // over from anything (StationMap.qml).
    MouseArea {
        objectName: "pointerStop"
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        preventStealing: true
        onWheel: wheel => wheel.accepted = true
    }

    Rectangle {
        objectName: "face" // what the controls' tests look for
        anchors.fill: parent
        radius: surface.radius
        color: surface.color
        border.color: Tokens.outline
        border.width: Tokens.outlineWidth
    }
}
