// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// What Add data asks of a file of high-water marks: the unit of its heights,
// which the file does not say.
ColumnLayout {
    id: fields

    required property MarksOptions options

    spacing: Tokens.space1

    FormLabel {
        text: qsTr("Unit of the heights")
    }
    SegmentedControl {
        objectName: "marksUnit"
        Accessible.name: qsTr("Unit of the heights")
        Layout.fillWidth: true
        model: fields.options.unitNames
        currentIndex: fields.options.unitIndex
        onActivated: index => fields.options.chooseUnit(index)
    }
    TextLabel {
        Layout.fillWidth: true
        Layout.preferredWidth: 0
        text: qsTr("Of the ground, the observed and the modeled elevations. The file does not say it.")
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        wrapMode: Text.Wrap
    }
}
