// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// The stations at one point of the map, fanned out round it so that each can be
// pressed (docs/gui-design.md §5.5, decision 154): a disc each, with a line to
// the point. A few have their names beside them; of more, a caption under the
// discs names the one pointed at or reached with the keys. `layout` says where
// all of it stands (view::fly_out), in the coordinates of the parent, which it
// fills.
//
// A click on a disc or Enter chooses it, with Shift compares it. The arrows go
// round, Home and End to the first and the last. Escape and a press outside the
// discs close it; such a press goes on to the map, and so does a wheel or a
// drag: only the discs and their names are in the popup's mask.
//
// It comes out of the point in one short move, and goes at once.
T.Popup {
    id: control

    required property StationChoices rows
    required property string heading
    // Set before it opens.
    property flyOutLayout layout
    property point hub
    // The keyboard opened it.
    property bool byKeyboard: false
    // The disc with the focus, and the one pointed at; -1 for none.
    property int current: 0
    property int hovered: -1
    // The keys chose the current one, so it is named as if pointed at.
    property bool keysMove: false
    readonly property int named: control.arrived === 1 && control.hovered >= 0 ? control.hovered : control.keysMove ? control.current : -1
    // 0 as it opens: every disc at the point; 1 in place.
    property real arrived: 1

    readonly property PopupCount openCount: PopupCount {
        shown: control.visible
    }

    signal chosen(int row)
    signal compareToggled(int row)

    function goTo(row: int) {
        control.current = row;
        control.keysMove = true;
        control.hovered = -1;
        discs.itemAt(row)?.forceActiveFocus(Qt.TabFocusReason);
    }
    // Does what `key` asks; whether it asks anything.
    function flyOutKey(key: int, shift: bool): bool {
        const count = control.rows.count;
        switch (key) {
        case Qt.Key_Right:
        case Qt.Key_Down:
            control.goTo((control.current + 1) % count);
            return true;
        case Qt.Key_Left:
        case Qt.Key_Up:
            control.goTo((control.current + count - 1) % count);
            return true;
        case Qt.Key_Home:
            control.goTo(0);
            return true;
        case Qt.Key_End:
            control.goTo(count - 1);
            return true;
        case Qt.Key_Return:
        case Qt.Key_Enter:
            if (shift)
                control.compareToggled(control.current);
            else
                control.chosen(control.current);
            return true;
        }
        return false;
    }

    width: control.parent?.width ?? 0
    height: control.parent?.height ?? 0
    // It fills the map, whatever lies at the window's edge.
    margins: -1
    padding: 0
    // The style decides the default, which may be a native window.
    popupType: T.Popup.Item
    focus: true
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside

    onAboutToShow: {
        control.contentItem.parent.containmentMask = mask;
        control.hovered = -1;
        control.keysMove = control.byKeyboard;
        control.current = Math.max(0, control.rows.selectedRow);
        arriving.stop();
        control.arrived = 1;
        if (Tokens.motion) {
            control.arrived = 0;
            arriving.start();
        }
    }
    onOpened: discs.itemAt(control.current)?.forceActiveFocus(control.byKeyboard ? Qt.TabFocusReason : Qt.PopupFocusReason)

    // Between the discs is the map.
    readonly property QtObject discsOnly: QtObject {
        id: mask

        function contains(point: point): bool {
            // On their way out they pass under the pointer, which may be about
            // to click again.
            if (control.arrived < 1)
                return false;
            for (let i = 0; i < discs.count; ++i) {
                const disc = discs.itemAt(i);
                if (disc && disc.contains(disc.mapFromItem(wheel, point)))
                    return true;
            }
            return false;
        }
    }

    readonly property NumberAnimation arrivingMotion: NumberAnimation {
        id: arriving

        target: control
        property: "arrived"
        to: 1
        duration: Tokens.durationMedium
        easing.type: Tokens.easing
    }

    contentItem: Item {
        id: wheel

        objectName: "flyOutWheel"
        Accessible.role: Accessible.List
        Accessible.name: control.heading

        Keys.onPressed: event => {
            event.accepted = control.flyOutKey(event.key, (event.modifiers & Qt.ShiftModifier) !== 0);
        }

        Repeater {
            model: control.visible ? control.rows.count : 0

            // From the point to a disc.
            delegate: Rectangle {
                id: spoke

                required property int index
                readonly property point end: control.layout.centerOf(spoke.index)
                readonly property real dx: spoke.end.x - control.hub.x
                readonly property real dy: spoke.end.y - control.hub.y

                x: control.hub.x
                y: control.hub.y - spoke.height / 2
                width: Math.hypot(spoke.dx, spoke.dy) * control.arrived
                height: Tokens.flyOutLineWidth
                transformOrigin: Item.Left
                rotation: Math.atan2(spoke.dy, spoke.dx) * 180 / Math.PI
                antialiasing: true
                color: Tokens.hoverRing
            }
        }

        // The point.
        Rectangle {
            objectName: "flyOutHub"
            x: control.hub.x - width / 2
            y: control.hub.y - height / 2
            width: Tokens.space2
            height: Tokens.space2
            radius: width / 2
            color: Tokens.hoverRing
            border.color: Tokens.markerStroke
        }

        Repeater {
            id: discs

            model: control.visible ? control.rows : null

            delegate: FlyOutDisc {
                layout: control.layout
                hub: control.hub
                arrived: control.arrived
                named: control.named
                onPointedChanged: {
                    if (pointed)
                        control.hovered = index;
                    else if (control.hovered === index)
                        control.hovered = -1;
                }
                onChosen: control.chosen(index)
                onCompareToggled: control.compareToggled(index)
            }
        }

        // What the discs cannot say themselves: the name of the one pointed at,
        // else how many there are.
        StationTag {
            id: caption

            readonly property FlyOutDisc spot: control.named >= 0 ? discs.itemAt(control.named) as FlyOutDisc : null
            readonly property bool wanted: !control.layout.labelled || (caption.spot?.isCut ?? false)

            objectName: "flyOutCaption"
            visible: caption.wanted
            opacity: control.arrived
            x: Math.max(Tokens.space2, Math.min(wheel.width - caption.width - Tokens.space2, control.layout.middle.x - caption.width / 2))
            y: control.layout.captionTop
            roomWidth: Tokens.stationListWidth
            name: caption.spot?.name ?? control.heading
            network: caption.spot?.network ?? ""
        }
    }
}
