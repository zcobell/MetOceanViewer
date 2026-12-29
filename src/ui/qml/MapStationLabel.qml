// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T
import QtLocation
import QtPositioning
import MetOceanViewer.Design

// The name of a marked station on the map (docs/gui-design.md §5.5): a
// pill to the right of its ring, the approved mockup's (A2) label, or to the
// left where the Details card or the window's edge would cut it off. A QML
// item, not a symbol layer, so the station layers never depend on the
// basemap's glyph server. Hidden while the mark is not shown.
//
// With other stations on its marker (`mark.more`, decision 161) the name is
// followed by their number, "+2", and the whole pill is a button that asks for
// them: it takes its own presses, which the map under it then does not get.
// Without, the map gets them.
MapQuickItem {
    id: label

    required property stationMark mark
    // The map it is on, and what covers it.
    required property Map stationMap
    required property MapLayout mapLayout
    // The stations here show already.
    property bool othersShown: false
    readonly property bool hasOthers: label.mark.shown && label.mark.more > 0
    readonly property alias button: pill

    // The pill was pressed.
    signal othersRequested

    // Where the station is on the map. (fromCoordinate tells of no change in
    // the map: what moves the station is read here.)
    readonly property point place: {
        const map = label.stationMap;
        const seen = map.width > 0 && map.height > 0 && map.zoomLevel >= 0 && map.center.isValid;
        return seen ? map.fromCoordinate(label.coordinate, false) : Qt.point(0, 0);
    }
    readonly property bool leftSide: {
        const layout = label.mapLayout;
        const reach = Tokens.space6 + pill.width;
        const besideCard = layout.detailsOpen && label.place.y > layout.detailsY - pill.height && label.place.y < layout.detailsY + layout.detailsHeight + pill.height;
        const edge = besideCard ? layout.detailsX : layout.windowWidth;
        return label.place.x + reach > edge - Tokens.space1 && label.place.x - reach > layout.closedDrawerRight;
    }

    visible: label.mark.shown
    coordinate: QtPositioning.coordinate(label.mark.at.lat, label.mark.at.lon)
    // The pill's near edge clear of the largest ring and of a compared
    // station's letter (test_station_style.cpp), its middle on the station's.
    anchorPoint.x: label.leftSide ? pill.width + Tokens.space6 : -Tokens.space6
    anchorPoint.y: pill.height / 2

    sourceItem: T.AbstractButton {
        id: pill

        readonly property string others: label.mark.more === 1 ? qsTr("1 more station here") : qsTr("%1 more stations here").arg(label.mark.more)
        readonly property bool toolTipWanted: (pill.hovered || pill.visualFocus) && label.hasOthers && !label.othersShown

        objectName: "stationsHereButton"
        implicitWidth: pill.implicitContentWidth + 2 * Tokens.space2
        implicitHeight: Tokens.chipHeight - Tokens.space1
        horizontalPadding: Tokens.space2
        verticalPadding: 0
        // Disabled, it leaves its presses and the pointer to the map.
        enabled: label.hasOthers
        focusPolicy: Qt.TabFocus
        text: label.mark.name
        Accessible.ignored: !label.hasOthers
        Accessible.role: Accessible.Button
        Accessible.name: pill.others
        Accessible.description: label.mark.name

        onClicked: label.othersRequested()
        // Set, not bound, so that Escape can close it.
        onToolTipWantedChanged: toolTip.visible = pill.toolTipWanted
        Keys.onReturnPressed: pill.click()
        Keys.onEnterPressed: pill.click()
        Keys.onEscapePressed: event => {
            event.accepted = toolTip.visible;
            toolTip.close();
        }

        contentItem: Item {
            implicitWidth: name.implicitWidth + (more.visible ? Tokens.radiusSmall + more.width : 0)

            TextLabel {
                id: name

                objectName: "stationLabelName"
                anchors.verticalCenter: parent.verticalCenter
                text: label.mark.name
                color: Tokens.textPrimary
                font.pixelSize: Tokens.labelSize
                font.weight: Tokens.weightSemiBold
            }
            Rectangle {
                id: more

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: label.hasOthers
                width: moreText.implicitWidth + arrow.width + 2 * Tokens.space1
                height: Tokens.moreCountHeight
                radius: height / 2
                color: Tokens.surfaceSunken

                NumberLabel {
                    id: moreText

                    objectName: "stationsHereCount"
                    x: Tokens.space1 + 1
                    anchors.verticalCenter: parent.verticalCenter
                    text: `+${Math.min(label.mark.more, 99)}`
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.captionSize
                    font.weight: Tokens.weightSemiBold
                    Accessible.ignored: true
                }
                Icon {
                    id: arrow

                    anchors.right: parent.right
                    anchors.rightMargin: Tokens.space1 - 1
                    anchors.verticalCenter: parent.verticalCenter
                    glyph: Icons.expand_more
                    size: Tokens.checkMarkSize
                }
            }
        }

        background: Rectangle {
            radius: height / 2
            color: Tokens.surfaceSolid
            border.color: Tokens.outline

            StateLayer {
                button: pill
                color: Tokens.textPrimary
                radius: parent.radius
            }
            FocusRing {
                visible: pill.visualFocus
                radius: parent.radius
            }
        }

        ToolTip {
            id: toolTip

            text: pill.others
        }
    }
}
