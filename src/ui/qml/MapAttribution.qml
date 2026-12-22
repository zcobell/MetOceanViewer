// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// What the shown basemap's data licenses require (docs/gui-design.md
// §5.1): each of MapSettings.attributionLinks as a link to its page, and
// the logo of attributionLogo, if any, beside them. The logo sits on the
// map, as its owner draws it (Mapbox's is white with a dark outline); the
// links on a box of the surface.
Row {
    id: root

    required property MapSettings mapSettings

    // A link was pressed: `link` is one of the table's pages
    // (view::basemap_table), opened by the window.
    signal linkRequested(url link)

    spacing: Tokens.space2
    layoutDirection: Qt.RightToLeft

    Rectangle {
        id: box

        implicitWidth: links.implicitWidth + 2 * Tokens.space1
        implicitHeight: links.implicitHeight + 2 * Tokens.space1
        color: Qt.alpha(Tokens.surfaceSolid, Tokens.mapOverlayOpacity)
        radius: Tokens.radiusSmall

        Row {
            id: links

            anchors.centerIn: parent
            spacing: Tokens.space2

            Repeater {
                model: root.mapSettings.attributionLinks

                T.AbstractButton {
                    id: link

                    required property var modelData

                    objectName: "attributionLink"
                    implicitWidth: label.implicitWidth
                    implicitHeight: label.implicitHeight
                    text: link.modelData.text
                    focusPolicy: Qt.StrongFocus
                    hoverEnabled: true
                    padding: 0
                    Accessible.role: Accessible.Link
                    Accessible.name: link.text
                    Keys.onReturnPressed: link.click()
                    Keys.onEnterPressed: link.click()
                    onClicked: root.linkRequested(link.modelData.url)

                    contentItem: TextLabel {
                        id: label

                        text: link.text
                        color: link.hovered ? Tokens.textPrimary : Tokens.textSecondary
                        font.pixelSize: Tokens.captionSize
                        font.underline: link.hovered
                    }

                    FocusRing {
                        visible: link.visualFocus
                    }
                }
            }
        }
    }

    Image {
        objectName: "attributionLogo"
        anchors.verticalCenter: box.verticalCenter
        visible: root.mapSettings.attributionLogo !== ""
        source: root.mapSettings.attributionLogo
        sourceSize.height: Tokens.iconSize
        fillMode: Image.PreserveAspectFit
        Accessible.role: Accessible.Graphic
        // The only logo in the basemap table (view::basemap_table) is Mapbox's.
        Accessible.name: qsTr("Mapbox logo")
    }
}
