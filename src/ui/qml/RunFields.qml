// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// What Add data asks of an output of ADCIRC (docs/phase6-design.md §2.1): what
// it holds, its station file and the units of the run (ASCII only), the
// coordinate system, the datum of water levels, the start of the run, and what
// the time shift of an imported one was for. What the file states is shown as
// read. RunOptions holds the answers and says what comes of each: under its
// field, or, in the color of a danger, why it cannot be right.
ColumnLayout {
    id: fields

    required property RunOptions options

    // The platform's file chooser is asked for the station file.
    signal stationFileRequested

    // The line under a field: what comes of the entry, or what is wrong with it.
    // The field has it as its description, and a new problem is told.
    component Note: RowLayout {
        id: note

        property string hint: ""
        property string problem: ""
        property string warning: ""

        // The reason, not `visible`: that is false as the dialog leaves.
        readonly property bool shown: note.hint !== "" || note.problem !== "" || note.warning !== ""
        // All of it but the problem, which a field has as its errorText.
        readonly property string help: [note.warning, note.hint].filter(text => text !== "").join("\n")
        readonly property string said: [note.problem, note.help].filter(text => text !== "").join("\n")

        onProblemChanged: {
            if (note.problem !== "" && note.visible)
                line.Accessible.announce(note.problem, Accessible.AnnouncementPoliteness.Polite);
        }

        Layout.fillWidth: true
        visible: note.shown
        spacing: Tokens.space2

        Icon {
            Layout.alignment: Qt.AlignTop
            visible: note.problem !== "" || note.warning !== ""
            glyph: note.problem !== "" ? Icons.error : Icons.warning
            filled: true
            size: Tokens.captionSize + Tokens.space1
            color: note.problem !== "" ? Tokens.danger : Tokens.warning
            Accessible.ignored: true
        }
        TextLabel {
            id: line

            objectName: "note"
            Layout.fillWidth: true
            Layout.preferredWidth: 0
            text: note.said
            color: note.problem !== "" ? Tokens.danger : Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            wrapMode: Text.Wrap
        }
    }
    component Field: ColumnLayout {
        property alias label: label.text

        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        spacing: Tokens.space1

        FormLabel {
            id: label
        }
    }

    spacing: Tokens.space4

    Field {
        label: qsTr("This file holds")
        visible: fields.options.ascii

        // One for each number of kinds: a SegmentedControl keeps its number.
        Repeater {
            model: [4, 2]

            Loader {
                id: choice

                required property int modelData

                Layout.fillWidth: true
                active: fields.options.kindNames.length === choice.modelData
                visible: choice.active

                sourceComponent: SegmentedControl {
                    objectName: "kindChoice"
                    Accessible.name: qsTr("This file holds")
                    model: fields.options.kindNames
                    currentIndex: fields.options.kindIndex
                    onActivated: index => fields.options.chooseKind(index)
                }
            }
        }
    }

    Field {
        label: qsTr("Station file")
        visible: fields.options.ascii

        FieldBackground {
            Layout.fillWidth: true
            outlined: false
            ringShown: false
            invalid: stationNote.problem !== ""

            Icon {
                id: fileIcon

                anchors.left: parent.left
                anchors.leftMargin: Tokens.space3
                anchors.verticalCenter: parent.verticalCenter
                glyph: Icons.description
                color: Tokens.textSecondary
                Accessible.ignored: true
            }
            TextLabel {
                objectName: "stationFileName"
                anchors.left: fileIcon.right
                anchors.leftMargin: Tokens.space2
                anchors.right: chooseButton.left
                anchors.rightMargin: Tokens.space2
                anchors.verticalCenter: parent.verticalCenter
                text: fields.options.stationFile === "" ? qsTr("None chosen") : fields.options.stationFile
                color: fields.options.stationFile === "" ? Tokens.textSecondary : Tokens.textPrimary
                elide: Text.ElideMiddle
                font.weight: fields.options.stationFile === "" ? Tokens.weightRegular : Tokens.weightMedium
                // The button says it.
                Accessible.ignored: true
            }
            Button {
                id: chooseButton

                objectName: "chooseStationFile"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Choose…")
                Accessible.name: qsTr("Choose the station file")
                Accessible.description: [fields.options.stationFile, stationNote.said].filter(text => text !== "").join("\n")
                onClicked: fields.stationFileRequested()
            }
        }
        Note {
            id: stationNote

            objectName: "stationFileNote"
            hint: fields.options.stationFileHint
            problem: fields.options.stationFileProblem
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: Tokens.space1

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space4

            // Those that are asked are equally wide.
            Field {
                Layout.preferredWidth: 0
                label: qsTr("Coordinate system (EPSG)")

                TextField {
                    id: crsField

                    objectName: "crsField"
                    Layout.fillWidth: true
                    maximumLength: 12
                    inputMethodHints: Qt.ImhDigitsOnly
                    invalid: crsNote.problem !== ""
                    errorText: crsNote.problem
                    helpText: crsNote.help
                    Accessible.name: qsTr("Coordinate system (EPSG)")
                    onTextEdited: fields.options.crs = crsField.text

                    Binding {
                        crsField.text: fields.options.crs
                    }
                }
            }
            Field {
                Layout.preferredWidth: 0
                label: qsTr("Units of the run")
                visible: fields.options.ascii

                PickerField {
                    id: unitsField

                    objectName: "unitsField"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Units of the run")
                    model: fields.options.unitsNames
                    currentIndex: fields.options.unitsIndex
                    displayText: unitsField.currentIndex < 0 ? qsTr("Choose") : unitsField.currentText
                    onActivated: index => fields.options.chooseUnits(index)
                }
            }
            Field {
                Layout.preferredWidth: 0
                label: qsTr("Datum of the water levels")
                visible: fields.options.asksDatum

                PickerField {
                    id: datumField

                    objectName: "datumField"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Datum of the water levels")
                    model: fields.options.datumNames
                    currentIndex: fields.options.datumIndex
                    displayText: datumField.currentIndex < 0 ? qsTr("Choose") : datumField.currentText
                    onActivated: index => fields.options.chooseDatum(index)
                }
            }
        }
        Note {
            id: crsNote

            objectName: "crsNote"
            hint: fields.options.crsHint
            problem: fields.options.crsProblem
            warning: fields.options.placeWarning
        }
        CheckBox {
            objectName: "exchangeBox"
            Layout.fillWidth: true
            Layout.leftMargin: -Tokens.space1
            visible: fields.options.offersExchange
            text: qsTr("Exchange longitude and latitude")
            checked: fields.options.exchanged
            onToggled: fields.options.exchanged = checked
        }
    }

    Field {
        label: qsTr("Run starts (cold start), UTC")
        visible: fields.options.asksStart

        RowLayout {
            Layout.fillWidth: true
            uniformCellSizes: true
            spacing: Tokens.space4

            CalendarField {
                id: dateField

                objectName: "startDate"
                Layout.fillWidth: true
                maximumLength: 40
                placeholderText: qsTr("Sep 5, 2004")
                Accessible.name: qsTr("Date of the start of the run, UTC")
                invalid: startNote.problem !== ""
                errorText: startNote.problem
                helpText: startNote.help
                onTextEdited: fields.options.startDate = dateField.text
                onCalendarRequested: dateField.toggleCalendar(fields.options.startDay(), fields.options.today())
                onPicked: day => fields.options.startDate = fields.options.dayText(day)

                Binding {
                    dateField.text: fields.options.startDate
                }
            }
            // Without a picture: beside the date's, which opens a calendar, a
            // clock would look like a button too.
            TextField {
                id: timeField

                objectName: "startTime"
                Layout.fillWidth: true
                maximumLength: 40
                placeholderText: qsTr("00:00")
                Accessible.name: qsTr("Time of the start of the run, UTC")
                invalid: startNote.problem !== ""
                errorText: startNote.problem
                helpText: startNote.help
                onTextEdited: fields.options.startTime = timeField.text

                Binding {
                    timeField.text: fields.options.startTime
                }
            }
        }
        Note {
            id: startNote

            objectName: "startNote"
            hint: fields.options.startHint
            problem: fields.options.startProblem
        }
    }
    Field {
        label: qsTr("Run starts (cold start)")
        visible: fields.options.statedStart !== ""

        TextLabel {
            objectName: "statedStart"
            Layout.fillWidth: true
            text: fields.options.statedStart
            font.weight: Tokens.weightMedium
            wrapMode: Text.Wrap
        }
        Note {
            hint: fields.options.startHint
        }
    }

    Field {
        label: qsTr("Shift in time")
        visible: fields.options.asksShift

        TextLabel {
            objectName: "shiftQuestion"
            Layout.fillWidth: true
            Layout.preferredWidth: 0
            text: fields.options.shiftQuestion
            wrapMode: Text.Wrap
        }
        ChoiceList {
            objectName: "shiftChoice"
            Layout.fillWidth: true
            Accessible.name: qsTr("Shift in time")
            Accessible.description: fields.options.shiftQuestion
            currentIndex: fields.options.shiftIndex
            onActivated: index => fields.options.chooseShift(index)

            Repeater {
                model: fields.options.shiftNames

                ChoiceRow {
                    required property int index
                    required property string modelData

                    glyph: index === 0 ? Icons.language : Icons.schedule
                    text: modelData
                    caption: fields.options.shiftHints[index] ?? ""
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: fields.options.offersShare
        spacing: 0

        CheckBox {
            objectName: "shareBox"
            Layout.fillWidth: true
            // Its box stands in line with the fields.
            Layout.leftMargin: -Tokens.space1
            text: fields.options.shareText
            checked: fields.options.share
            Accessible.description: fields.options.shareValues
            onToggled: fields.options.share = checked
        }
        TextLabel {
            objectName: "shareValues"
            Layout.fillWidth: true
            Layout.leftMargin: Tokens.checkBoxSize + Tokens.space2
            visible: fields.options.shareValues !== ""
            text: fields.options.shareValues
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            wrapMode: Text.Wrap
            // The box's description.
            Accessible.ignored: true
        }
    }
}
