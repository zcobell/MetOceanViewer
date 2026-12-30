// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// Details' "Also here" (docs/gui-design.md §4.7, decision 161): the other
// stations at the selected one's place. One of them is on the button, which
// selects it; of more it says how many and opens the list of them. Its user
// hides it while there is none.
RowLayout {
    id: row

    required property AlsoHere alsoHere
    readonly property int count: row.alsoHere.rows.count
    readonly property bool single: row.count === 1

    spacing: Tokens.space2

    TextLabel {
        text: qsTr("Also here")
        color: Tokens.textSecondary
        font.pixelSize: Tokens.labelSize
        // The button says it.
        Accessible.ignored: true
    }

    Chip {
        id: chip

        objectName: "alsoHereButton"
        Layout.maximumWidth: chip.implicitWidth
        Layout.fillWidth: true
        horizontalPadding: Tokens.space2
        text: row.single ? row.alsoHere.firstDetail : qsTr("%1 stations").arg(row.count)
        Accessible.name: qsTr("Also here: %1").arg(chip.text)
        onClicked: {
            if (row.single)
                row.alsoHere.choose(0);
            else
                others.toggle();
        }

        contentItem: RowLayout {
            spacing: Tokens.space1

            StationDisc {
                visible: row.single
                size: Tokens.moreCountHeight
                source: row.alsoHere.firstSource
                layerColor: row.alsoHere.firstColor
            }
            TextLabel {
                Layout.fillWidth: true
                text: chip.text
                font.pixelSize: Tokens.captionSize
                font.weight: Tokens.weightMedium
                Accessible.ignored: true
            }
            Icon {
                visible: !row.single
                glyph: Icons.expand_more
                size: Tokens.checkMarkSize
            }
        }

        StationChoiceList {
            id: others

            objectName: "alsoHereList"
            y: chip.height + Tokens.space1
            width: Tokens.stationListWidth
            roomHeight: others.wantedHeight
            rows: row.alsoHere.rows
            heading: qsTr("%1 stations also here").arg(row.count)
            onChosen: index => {
                others.close();
                row.alsoHere.choose(index);
            }
            onCompareToggled: index => row.alsoHere.toggleCompared(index)
        }
    }

    // Holds the button to the left.
    Item {
        Layout.fillWidth: true
        Layout.preferredWidth: 0
    }
}
