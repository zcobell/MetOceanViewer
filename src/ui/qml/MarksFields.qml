// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// What Add data asks of a file of high-water marks: the unit of its heights,
// which the file does not say, and under More the classes of error that its
// layer starts with.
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

    Button {
        id: more

        // What is wrong there is never hidden.
        readonly property bool open: more.checked || fields.options.limits.problem !== ""

        objectName: "marksMore"
        Layout.topMargin: Tokens.space2
        variant: Button.Quiet
        glyph: more.open ? Icons.expand_more : Icons.chevron_right
        text: qsTr("More")
        checkable: true
        Accessible.checkable: true
        Accessible.checked: more.open
    }

    RowLayout {
        Layout.fillWidth: true
        visible: more.open
        spacing: Tokens.space2

        FormLabel {
            Layout.fillWidth: true
            text: qsTr("Classes of error, modeled − observed")
        }
        LinkButton {
            objectName: "resetClasses"
            text: qsTr("Reset")
            Accessible.name: qsTr("Reset the classes")
            onClicked: fields.options.limits.reset()
        }
    }
    LimitFields {
        objectName: "marksClasses"
        Layout.fillWidth: true
        visible: more.open
        limits: fields.options.limits
    }
}
