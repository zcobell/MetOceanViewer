// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design
import "chart"

// One station of the fly-out (StationFlyOut): its disc, and its name beside it
// where `layout` has room for the names. All of it is one button.
T.AbstractButton {
    id: spot

    // The station's row of StationChoices.
    required property int index
    required property string name
    required property string network
    required property string source
    required property layerColor layerColor
    required property bool selected
    required property chartColor mark
    required property string spokenName
    required property string spokenDetail

    // Where it stands: `arrived` of the way from the point to its place.
    required property flyOutLayout layout
    required property point hub
    required property real arrived
    // The row of the disc that is named now.
    required property int named

    readonly property bool isNamed: spot.named === spot.index
    readonly property bool pointed: spot.hovered
    // Its name does not fit beside it.
    readonly property bool isCut: tag.visible && tag.isCut

    // Clicked; with Shift.
    signal chosen
    signal compareToggled

    QtObject {
        id: place

        readonly property real disc: 2 * spot.layout.discRadius
        readonly property bool left: spot.layout.isLeft(spot.index)
        readonly property point end: spot.layout.centerOf(spot.index)
        readonly property real x: spot.hub.x + (place.end.x - spot.hub.x) * spot.arrived - place.disc / 2
        readonly property real y: spot.hub.y + (place.end.y - spot.hub.y) * spot.arrived - place.disc / 2
        readonly property real beside: tag.visible ? tag.width + Tokens.radiusSmall : 0
        // Shift was down as the button was pressed.
        property bool compares: false
    }

    objectName: `flyOutDisc${spot.index}`
    x: place.left ? place.x - place.beside : place.x
    y: place.y
    z: spot.isNamed ? 1 : 0
    width: place.disc + place.beside
    height: place.disc
    text: spot.name
    focusPolicy: Qt.NoFocus
    Accessible.role: Accessible.ListItem
    Accessible.name: spot.spokenName
    Accessible.description: spot.spokenDetail
    Accessible.selected: spot.selected

    onClicked: {
        const compares = place.compares;
        place.compares = false;
        if (compares)
            spot.compareToggled();
        else
            spot.chosen();
    }

    // A click says nothing of the keys held.
    PointHandler {
        id: press

        acceptedButtons: Qt.LeftButton
        onActiveChanged: {
            if (press.active)
                place.compares = (press.point.modifiers & Qt.ShiftModifier) !== 0;
        }
    }
    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    contentItem: Item {
        Item {
            x: place.left ? place.beside : 0
            width: place.disc
            height: place.disc

            // The selected one's ring, as on the map.
            Rectangle {
                objectName: "flyOutSelected"
                visible: spot.selected
                anchors.fill: parent
                anchors.margins: -5
                radius: width / 2
                color: "transparent"
                border.color: Tokens.selectionRing
                border.width: 3
            }
            // That of the one pointed at or reached with the keys.
            Rectangle {
                objectName: "flyOutNamed"
                visible: spot.isNamed
                anchors.fill: parent
                anchors.margins: -2
                radius: width / 2
                color: "transparent"
                border.color: Tokens.hoverRing
                border.width: 2
            }
            StationDisc {
                anchors.fill: parent
                size: place.disc
                source: spot.source
                layerColor: spot.layerColor
            }
            LetterDisc {
                x: parent.width - 0.6 * width
                y: -0.4 * height
                visible: spot.mark.hasLetter
                letter: spot.mark.letter
                ink: spot.mark.hasLetter ? Tokens.seriesColor(spot.mark) : "transparent"
            }
        }
        StationTag {
            id: tag

            anchors.verticalCenter: parent.verticalCenter
            x: place.left ? 0 : place.disc + Tokens.radiusSmall
            visible: spot.layout.labelled
            opacity: spot.arrived
            roomWidth: spot.layout.labelRoom(spot.index)
            name: spot.name
            network: spot.network
        }
    }
}
