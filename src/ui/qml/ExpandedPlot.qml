// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer
import MetOceanViewer.Design

// The scatter plot over the window, in the frame of the expanded chart: the
// statistics and how it is plotted at the left, the plot as large as it can be,
// and the classes of error with their counts at the right. The card's plot is to
// be `paused` while this one is visible.
//
// Selecting a mark closes it, as that closes the plot (HwmPlotPanel). The plot
// has the focus at first, with a ring if what opened this had one. Escape takes
// the keyboard's mark away, then closes.
DialogFrame {
    id: dialog

    required property HwmPlotPanel panel

    // The dialog that edits the classes is wanted.
    signal classesRequested
    // As HwmExportButton's.
    signal savePlotRequested(int format)
    signal saveMarksRequested

    width: (dialog.parent?.width ?? 0) - 2 * dialog.margins
    height: (dialog.parent?.height ?? 0) - 2 * dialog.margins
    bodyPadding: 0
    title: dialog.panel.title
    subtitle: dialog.panel.facts
    glyph: Icons.scatter_plot
    // Where the Expand button is.
    growsFrom: PopupMotion.TopRight
    headerControls: HwmExportButton {
        objectName: "exportPlotButton"
        panel: dialog.panel
        onPlotRequested: format => dialog.savePlotRequested(format)
        onMarksRequested: dialog.saveMarksRequested()
    }

    QtObject {
        id: own

        property bool openedByKeyboard: false
    }

    // Wherever the focus is in the dialog, whose own Escape would close it. Not
    // while another dialog is open over it: Qt keeps a shortcut from firing
    // under a modal popup.
    Shortcut {
        sequence: "Esc"
        enabled: dialog.opened && ((made.item as Body)?.plot.walking ?? false)
        onActivated: (made.item as Body).plot.stopWalking()
    }

    onAboutToShow: own.openedByKeyboard = QuietFocus.isRinged(dialog.parent.Window.activeFocusItem)
    onOpened: QuietFocus.give((made.item as Body).plot, own.openedByKeyboard ? Qt.ShortcutFocusReason : Qt.PopupFocusReason)

    component Body: Item {
        id: content

        readonly property ScatterPlot plot: plot

        FocusScroller {
            id: settings

            objectName: "plotSettings"
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.margins: Tokens.space4 - settings.room
            width: Tokens.legendWidth - 2 * (Tokens.space4 - settings.room)

            SectionHeading {
                text: qsTr("Statistics")
            }
            HwmStatistics {
                objectName: "statistics"
                Layout.fillWidth: true
                Layout.topMargin: Tokens.space1
                panel: dialog.panel
            }
            HwmZeroSwitch {
                Layout.fillWidth: true
                Layout.topMargin: Tokens.space3
                panel: dialog.panel
                text: qsTr("Through zero")
            }
            TextLabel {
                Layout.topMargin: Tokens.space3
                text: qsTr("Band around the average error")
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                // The control carries it.
                Accessible.ignored: true
            }
            HwmBandControl {
                Layout.fillWidth: true
                Layout.topMargin: Tokens.space1
                panel: dialog.panel
            }
            HwmPlotKeys {
                objectName: "plotKeys"
                Layout.fillWidth: true
                Layout.topMargin: Tokens.space4
                panel: dialog.panel
            }
        }

        Rectangle {
            x: Tokens.legendWidth - width
            width: Tokens.outlineWidth
            height: parent.height
            color: Tokens.divider
        }

        ScatterPlot {
            id: plot

            objectName: "expandedPlot"
            x: Tokens.legendWidth + Tokens.space5
            y: Tokens.space4
            width: content.width - plot.x - Tokens.plotClassesMinWidth - 2 * Tokens.space5
            maximumHeight: content.height - 2 * Tokens.space4
            panel: dialog.panel
            surface: dialog.panel.expanded
            Accessible.name: qsTr("Scatter plot of %1").arg(dialog.panel.title)
        }

        ColumnLayout {
            anchors.left: parent.left
            // Beside the square, which may be narrower than its item.
            anchors.leftMargin: plot.x + plot.gutter + plot.side + Tokens.space6
            anchors.right: parent.right
            anchors.rightMargin: Tokens.space5
            anchors.top: plot.top
            spacing: Tokens.space1

            RowLayout {
                Layout.fillWidth: true
                spacing: Tokens.space2

                TextLabel {
                    Layout.fillWidth: true
                    text: dialog.panel.differenceName
                    font.pixelSize: Tokens.labelSize
                    font.weight: Tokens.weightSemiBold
                    Accessible.role: Accessible.Heading
                }
                LinkButton {
                    objectName: "plotClassesButton"
                    // Its text ends where the counts do.
                    Layout.rightMargin: -Tokens.space2
                    text: qsTr("Classes…")
                    onClicked: dialog.classesRequested()
                }
            }
            HwmClassBars {
                objectName: "classBars"
                Layout.fillWidth: true
                panel: dialog.panel
            }
            TextLabel {
                objectName: "plotHint"
                Layout.fillWidth: true
                Layout.topMargin: Tokens.space4
                text: qsTr("Hover a mark, or use the arrow keys. The mark is ringed on the map too; Enter shows its card.")
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                wrapMode: Text.Wrap
            }
        }
    }

    Loader {
        id: made

        anchors.fill: parent
        // And while its picture is taken and fades.
        active: dialog.visible || dialog.motion.picture !== null
        sourceComponent: Body {}
    }
}
