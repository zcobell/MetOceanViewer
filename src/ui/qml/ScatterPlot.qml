// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Shapes
import MetOceanViewer
import MetOceanViewer.Design

// The scatter plot of a layer of high-water marks: modeled over observed, a
// square with one scale for both axes. Under the discs lie the band round the
// average error, the line where model and mark agree, and the regression; what
// they mean is in the words beside it (HwmPlotKeys).
//
// The mark under the pointer has a ring and its values in a card, and the
// selected mark has the selection's ring, both as on the map. A click selects
// the mark that is pointed at. It is one Tab stop. Keys: the arrow keys go to
// the next mark by its observed (← →) or modeled (↑ ↓) height, Home and End to
// the lowest and the highest; Enter and Space select the mark, which closes the
// plot and shows its card, or expand the plot where it points at none; Escape
// points at none.
//
// It is as wide as it is told, and as high as that makes the square, but no
// higher than `maximumHeight` lets it. Its user gives it an accessible name.
Item {
    id: plot

    required property HwmPlotPanel panel
    // The drawing of it to show: panel.card or panel.expanded.
    required property HwmPlotSurface surface
    // 0 for no limit.
    property real maximumHeight: 0
    // Another view shows the plot meanwhile: nothing is drawn here.
    property bool paused: false

    // The side of the square, and how far from the left it begins.
    readonly property real side: {
        const across = plot.width - plot.gutter - own.overhang;
        const down = plot.maximumHeight > 0 ? plot.maximumHeight - own.above - own.below : across;
        return Math.max(0, Math.floor(Math.min(across, down)));
    }
    readonly property real gutter: Math.ceil(own.widestLabel) + Tokens.chartLabelGap
    // The keys lead from mark to mark. Escape is then this item's.
    readonly property bool walking: plot.panel.walking

    // Enter with no mark to select.
    signal expandRequested

    function stopWalking() {
        plot.panel.stopPointing();
    }

    implicitHeight: own.above + plot.side + own.below

    QtObject {
        id: own

        readonly property hwmPlotLines lines: plot.panel.lines
        readonly property real widestLabel: Math.max(0, ...own.lines.ticks.map(tick => tickFont.advanceWidth(tick.text)))
        // Half of the last label under the plot stands right of it.
        readonly property real overhang: Math.ceil(own.widestLabel / 2)
        // The names of the axes, and the labels, over and under the square.
        readonly property real above: modeledName.height + Tokens.space2
        readonly property real below: Tokens.chartAxisHeight + observedName.height

        // A place, in shares of the side, in pixels.
        function px(at: point): point {
            return Qt.point(at.x * plot.side, at.y * plot.side);
        }
    }

    FontMetrics {
        id: tickFont

        font.pixelSize: Tokens.captionSize
        font.features: ({
                "tnum": 1
            })
    }

    // One Tab stop: a press gives it no ring.
    focusPolicy: Qt.TabFocus
    Keys.enabled: !plot.paused
    Keys.onPressed: event => {
        const steps = {
            [Qt.Key_Left]: HwmPlotPanel.Left,
            [Qt.Key_Right]: HwmPlotPanel.Right,
            [Qt.Key_Down]: HwmPlotPanel.Down,
            [Qt.Key_Up]: HwmPlotPanel.Up,
            [Qt.Key_Home]: HwmPlotPanel.First,
            [Qt.Key_End]: HwmPlotPanel.Last
        };
        event.accepted = true;
        switch (event.key) {
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Space:
            if (!event.isAutoRepeat && !plot.panel.choosePointed())
                plot.expandRequested();
            return;
        case Qt.Key_Escape:
            event.accepted = plot.panel.stopPointing();
            return;
        }
        const step = steps[event.key];
        if (step === undefined || event.modifiers & ~Qt.KeypadModifier) {
            event.accepted = false;
            return;
        }
        plot.panel.step(step);
    }

    Accessible.role: Accessible.Chart
    Accessible.focusable: true
    Accessible.description: qsTr("%1. Arrow keys go from mark to mark. Enter shows its card.").arg(plot.panel.description)

    Binding {
        plot.surface.side: plot.side
        plot.surface.active: plot.visible && !plot.paused
    }
    Component.onDestruction: plot.surface.active = false

    Connections {
        target: plot.panel

        // Where the user has gone meanwhile, that is what is read out.
        function onAnnounced(text: string) {
            if (plot.activeFocus)
                plot.Accessible.announce(text);
        }
    }

    // An axis' name with its unit.
    component AxisName: RowLayout {
        id: axis

        required property string name

        spacing: Tokens.space1

        TextLabel {
            Layout.alignment: Qt.AlignBaseline
            text: axis.name
            font.pixelSize: Tokens.labelSize
            font.weight: Tokens.weightSemiBold
            Accessible.ignored: true
        }
        TextLabel {
            Layout.alignment: Qt.AlignBaseline
            text: plot.panel.unit
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            Accessible.ignored: true
        }
    }

    // A line of the plot, from end to end.
    component PlotLine: ShapePath {
        id: line

        property list<point> ends

        fillColor: "transparent"
        capStyle: ShapePath.FlatCap

        PathPolyline {
            path: line.ends.map(own.px)
        }
    }

    // A disc of a mark that stands out, over all others, in a ring.
    component RingedMark: Item {
        id: ringed

        required property hwmPlotMark mark
        required property color ringColor
        readonly property real radius: discs.radius * ringed.mark.hwmClass.share

        visible: ringed.mark.shown
        x: own.px(ringed.mark.at).x
        y: own.px(ringed.mark.at).y

        Rectangle {
            objectName: "ring"
            anchors.centerIn: parent
            width: 2 * ringed.radius + 2 * Tokens.plotRingGap + 2 * border.width
            height: width
            radius: width / 2
            color: Tokens.surfaceSolid
            border.width: Tokens.plotRingWidth
            border.color: ringed.ringColor
        }
        Rectangle {
            objectName: "ringedDisc"
            anchors.centerIn: parent
            width: 2 * ringed.radius
            height: width
            radius: width / 2
            color: Tokens.hwmColor(ringed.mark.hwmClass)
            border.width: Tokens.outlineWidth
            border.color: Tokens.hwmEdge
        }
    }

    AxisName {
        id: modeledName

        objectName: "modeledName"
        visible: own.lines.plotted
        name: plot.panel.modeledName
    }

    AxisName {
        id: observedName

        objectName: "observedName"
        visible: own.lines.plotted
        name: plot.panel.observedName
        x: square.x + square.width - width
        y: square.y + square.height + Tokens.chartAxisHeight
    }

    // The labels, left of the plot and under it.
    Repeater {
        model: own.lines.ticks

        delegate: Item {
            id: tick

            required property hwmPlotTick modelData
            readonly property real along: tick.modelData.share * plot.side

            x: square.x
            y: square.y

            NumberLabel {
                objectName: "modeledTick"
                x: -width - Tokens.chartLabelGap
                y: Math.round(plot.side - tick.along - height / 2)
                text: tick.modelData.text
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                Accessible.ignored: true
            }
            NumberLabel {
                objectName: "observedTick"
                x: Math.round(tick.along - width / 2)
                y: plot.side + Tokens.space1
                text: tick.modelData.text
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                Accessible.ignored: true
            }
        }
    }

    Item {
        id: square

        objectName: "plotSquare"
        x: plot.gutter
        y: own.above
        width: plot.side
        height: plot.side

        // The triangles of shapes and discs have hard edges, so they are drawn
        // into a texture that takes four samples a pixel. Its texels must be the
        // screen's pixels (DevicePixels.whole). It reaches past the plot by the
        // discs at its edge.
        Item {
            id: canvas

            readonly property int margin: DevicePixels.whole(Tokens.plotDiscRadius + 1, DevicePixels.ratioOf(plot))

            objectName: "canvas"
            x: -canvas.margin
            y: -canvas.margin
            width: DevicePixels.whole(plot.side + 2 * canvas.margin, DevicePixels.ratioOf(plot))
            height: canvas.width
            layer.enabled: plot.visible && own.lines.plotted
            layer.samples: 4

            Item {
                x: canvas.margin
                y: canvas.margin
                width: plot.side
                height: plot.side

                Shape {
                    objectName: "band"
                    anchors.fill: parent
                    preferredRendererType: Shape.GeometryRenderer

                    ShapePath {
                        fillColor: Tokens.accentSoft
                        strokeColor: "transparent"

                        PathPolyline {
                            path: own.lines.band.map(own.px)
                        }
                    }
                }

                Repeater {
                    model: own.lines.ticks

                    delegate: Item {
                        id: rule

                        required property hwmPlotTick modelData
                        readonly property real along: rule.modelData.share * plot.side
                        readonly property bool atEdge: rule.modelData.share === 0
                        readonly property real thickness: DevicePixels.thickness(Tokens.chartRuleWidth, DevicePixels.ratioOf(plot))

                        Rectangle {
                            objectName: "gridLine"
                            y: DevicePixels.edge(plot.side - rule.along, height, DevicePixels.ratioOf(plot))
                            width: plot.side
                            height: rule.thickness
                            color: rule.atEdge ? Tokens.axisLine : Tokens.gridLine
                        }
                        Rectangle {
                            x: DevicePixels.edge(rule.along, width, DevicePixels.ratioOf(plot))
                            width: rule.thickness
                            height: plot.side
                            color: rule.atEdge ? Tokens.axisLine : Tokens.gridLine
                        }
                    }
                }

                Shape {
                    objectName: "lines"
                    anchors.fill: parent
                    visible: own.lines.plotted
                    preferredRendererType: Shape.GeometryRenderer

                    PlotLine {
                        ends: own.lines.bandUpper
                        strokeColor: Tokens.textAccent
                        strokeWidth: Tokens.plotBandLineWidth
                        strokeStyle: ShapePath.DashLine
                        dashPattern: Tokens.plotBandDashes
                    }
                    PlotLine {
                        ends: own.lines.bandLower
                        strokeColor: Tokens.textAccent
                        strokeWidth: Tokens.plotBandLineWidth
                        strokeStyle: ShapePath.DashLine
                        dashPattern: Tokens.plotBandDashes
                    }
                    PlotLine {
                        ends: own.lines.agreement
                        strokeColor: Tokens.textSecondary
                        strokeWidth: Tokens.chartSecondaryLineWidth
                    }
                    PlotLine {
                        ends: own.lines.regression
                        strokeColor: Tokens.textAccent
                        strokeWidth: Tokens.chartLineWidth
                    }
                }

                MarkDiscs {
                    id: discs

                    objectName: "discs"
                    anchors.fill: parent
                    discs: plot.surface.discs
                    classColors: Tokens.hwmClasses
                    edgeColor: Tokens.hwmEdge
                    edgeWidth: Tokens.outlineWidth
                    radius: Tokens.plotDiscRadius
                }
            }
        }

        RingedMark {
            objectName: "chosenMark"
            mark: plot.panel.chosen
            ringColor: Tokens.selectionRing
        }
        RingedMark {
            objectName: "pointedMark"
            visible: mark.shown && mark.name !== plot.panel.chosen.name
            mark: plot.panel.pointed
            ringColor: Tokens.hoverRing
        }

        TextLabel {
            objectName: "nothingPlotted"
            anchors.fill: parent
            visible: !own.lines.plotted || discs.tooMany
            text: own.lines.plotted ? qsTr("Too many marks to draw") : plot.panel.problem
            color: Tokens.textSecondary
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.Wrap
        }

        // The pointer points at a mark from outside the plot too, as far as its
        // disc reaches.
        MouseArea {
            id: pointer

            objectName: "plotPointer"
            anchors.fill: parent
            anchors.margins: -Tokens.plotDiscRadius
            enabled: own.lines.plotted && !plot.paused
            hoverEnabled: true
            cursorShape: plot.panel.pointed.shown && !plot.walking ? Qt.PointingHandCursor : Qt.ArrowCursor
            // The plot itself speaks.
            Accessible.ignored: true

            function point(mouse: point) {
                plot.panel.pointAt(plot.surface, mouse.x - Tokens.plotDiscRadius, mouse.y - Tokens.plotDiscRadius);
            }

            // Where it rests in the window, once it was told. Whatever changes
            // under a pointer that rests is told as a move too, and must not end
            // the walk by keys.
            property bool rests: false
            property point restsAt

            onPositionChanged: mouse => {
                const at = pointer.mapToItem(null, mouse.x, mouse.y);
                const first = !pointer.rests;
                const moved = at.x !== pointer.restsAt.x || at.y !== pointer.restsAt.y;
                pointer.rests = true;
                pointer.restsAt = at;
                if (first ? !plot.walking : moved)
                    pointer.point(Qt.point(mouse.x, mouse.y));
            }
            onPressed: mouse => {
                QuietFocus.give(plot, Qt.MouseFocusReason);
                pointer.point(Qt.point(mouse.x, mouse.y));
            }
            onExited: {
                pointer.rests = false;
                if (!plot.walking)
                    plot.panel.stopPointing();
            }
            onClicked: plot.panel.choosePointed()
        }

        // The values of the mark pointed at, beside it.
        Item {
            id: readout

            readonly property hwmPlotMark mark: plot.panel.pointed
            readonly property point at: own.px(readout.mark.at)
            readonly property bool after: readout.at.x + Tokens.space3 + readout.width <= plot.side
            readonly property bool under: readout.at.y + Tokens.space3 + readout.height <= plot.side

            objectName: "markReadout"
            visible: readout.mark.shown
            enabled: false
            x: Math.round(readout.after ? readout.at.x + Tokens.space3 : Math.max(0, readout.at.x - Tokens.space3 - readout.width))
            y: Math.round(readout.under ? readout.at.y + Tokens.space3 : Math.max(0, readout.at.y - Tokens.space3 - readout.height))
            width: Math.ceil(values.implicitWidth) + 2 * Tokens.space3
            height: Math.ceil(values.implicitHeight) + 2 * Tokens.space2
            Accessible.ignored: true

            RaisedSurface {
                anchors.fill: parent
                elevation: Tokens.elevationCard
                color: Tokens.surfaceSolid
                radius: Tokens.radiusMedium
            }

            Grid {
                id: values

                x: Tokens.space3
                y: Tokens.space2
                columns: 1
                rowSpacing: Tokens.space1

                TextLabel {
                    objectName: "readoutName"
                    text: readout.mark.name
                    font.pixelSize: Tokens.captionSize
                    font.weight: Tokens.weightSemiBold
                    Accessible.ignored: true
                }

                Repeater {
                    model: [[plot.panel.observedName, readout.mark.observed], [plot.panel.modeledName, readout.mark.modeled], [qsTr("Error"), readout.mark.error]]

                    delegate: Item {
                        id: value

                        required property list<string> modelData

                        implicitWidth: Tokens.plotReadoutWidth
                        implicitHeight: number.implicitHeight

                        TextLabel {
                            text: value.modelData[0]
                            color: Tokens.textSecondary
                            font.pixelSize: Tokens.captionSize
                            Accessible.ignored: true
                        }
                        NumberLabel {
                            id: number

                            objectName: "readoutValue"
                            anchors.right: parent.right
                            text: value.modelData[1]
                            font.pixelSize: Tokens.captionSize
                            font.weight: Tokens.weightSemiBold
                            Accessible.ignored: true
                        }
                    }
                }
            }
        }
    }

    FocusRing {
        visible: QuietFocus.isRinged(plot)
        radius: Tokens.radiusSmall
    }
}
