// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// What the heading of the Details card looks like, for a station
// (StationHeading) and for a set of them (CompareHeading): a badge in a color of
// its own, a small line, the title, and the lines declared inside it.
RowLayout {
    id: heading

    required property color badgeColor
    required property string badgeGlyph
    // The small line over the title.
    required property string overline
    required property string title
    // The lines under the title.
    default property alias lines: texts.data

    spacing: Tokens.space3

    Rectangle {
        Layout.alignment: Qt.AlignTop
        implicitWidth: Tokens.detailsBadgeSize
        implicitHeight: Tokens.detailsBadgeSize
        radius: Tokens.radiusMedium
        color: Qt.alpha(heading.badgeColor, Tokens.dark ? 0.22 : 0.12)

        Icon {
            anchors.centerIn: parent
            glyph: heading.badgeGlyph
            filled: true
            color: heading.badgeColor
        }
    }

    ColumnLayout {
        id: texts

        Layout.fillWidth: true
        spacing: 2

        SectionHeading {
            objectName: "cardOverline"
            Layout.fillWidth: true
            text: heading.overline
            Accessible.role: Accessible.StaticText
        }

        TextLabel {
            objectName: "cardTitle"
            Layout.fillWidth: true
            text: heading.title
            font.pixelSize: Tokens.titleSize
            font.weight: Tokens.weightSemiBold
            Accessible.role: Accessible.Heading
        }
    }
}
