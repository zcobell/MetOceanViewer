// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Shapes
import MetOceanViewer
import MetOceanViewer.Design

// What the lines of a scatter plot are: the regression with its equation, or why
// there is none; where model and mark agree; and the band round the average
// error.
Column {
    id: keys

    required property HwmPlotPanel panel

    spacing: Tokens.space1

    // A piece of the line, and its meaning.
    component Key: Item {
        id: key

        required property string text
        required property color lineColor
        property real lineWidth: Tokens.chartSecondaryLineWidth
        // The band, between two dashed lines.
        property bool isBand: false

        width: keys.width
        implicitHeight: Math.max(Tokens.space4, meaning.implicitHeight)
        Accessible.role: Accessible.StaticText
        Accessible.name: key.text

        Rectangle {
            anchors.verticalCenter: meaning.top
            anchors.verticalCenterOffset: Tokens.space2
            width: Tokens.space4
            height: key.isBand ? Tokens.space2 : key.lineWidth
            color: key.isBand ? Tokens.accentSoft : key.lineColor

            Shape {
                anchors.fill: parent
                visible: key.isBand
                preferredRendererType: Shape.GeometryRenderer

                ShapePath {
                    fillColor: "transparent"
                    strokeColor: key.lineColor
                    strokeWidth: 1
                    strokeStyle: ShapePath.DashLine
                    dashPattern: Tokens.plotBandDashes
                    capStyle: ShapePath.FlatCap

                    PathMultiline {
                        paths: [[Qt.point(0, 0.5), Qt.point(Tokens.space4, 0.5)], [Qt.point(0, Tokens.space2 - 0.5), Qt.point(Tokens.space4, Tokens.space2 - 0.5)]]
                    }
                }
            }
        }
        TextLabel {
            id: meaning

            anchors.left: parent.left
            anchors.leftMargin: Tokens.space4 + Tokens.space2
            anchors.right: parent.right
            text: key.text
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            wrapMode: Text.Wrap
            Accessible.ignored: true
        }
    }

    Key {
        objectName: "regressionKey"
        visible: keys.panel.equation !== ""
        text: qsTr("Regression, %1").arg(keys.panel.equation)
        lineColor: Tokens.textAccent
        lineWidth: Tokens.chartLineWidth
    }
    Key {
        objectName: "agreementKey"
        visible: keys.panel.lines.plotted
        text: qsTr("Modeled = observed")
        lineColor: Tokens.textSecondary
    }
    Key {
        objectName: "bandKey"
        visible: keys.panel.lines.band.length > 0
        text: qsTr("Average error ± %1 σ").arg(keys.panel.band)
        lineColor: Tokens.textAccent
        isBand: true
    }
    TextLabel {
        objectName: "noRegression"
        width: keys.width
        // Without axes the plot itself says it.
        visible: keys.panel.lines.plotted && keys.panel.problem !== ""
        text: keys.panel.problem
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        wrapMode: Text.Wrap
    }
}
