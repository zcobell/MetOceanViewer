// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Shapes
import MetOceanViewer

// The lines and lone points of one pane of a chart, and nothing else: no
// axis, grid, label or crosshair, and no input (docs/chart-design.md §3.2,
// K6). It draws what `surface` shows, by itself, on each of its frames. The
// layer is the plot: a point lies at the pixel that the surface's ticks and
// crosshair have for its time and value.
//
// The properties are the interface. How the lines are drawn is this file's and
// src/ui/chart/'s alone.
Item {
    id: lines

    required property ChartSurface surface
    // The row in surface.panes; -1 draws the surface's overview.
    required property int pane

    // From Tokens, so that the layer reads none itself. A change applies at
    // once, without a new frame.
    required property real lineWidth
    required property real secondaryLineWidth
    required property list<real> predictedDash
    required property real pointSize
    required property list<color> seriesColors
    required property list<color> slotColors

    // How many lines are drawn now: a series has one more than its gaps.
    readonly property int drawnLines: feeder.lineCount

    // The color of an app::PaneSeries.
    function inkOf(letter: string, swatch: int): color {
        return letter === "" ? lines.seriesColors[swatch] : lines.slotColors[swatch];
    }

    LineFeeder {
        id: feeder

        objectName: "feeder"
        surface: lines.surface
        pane: lines.pane
    }

    // The plot's edges cut the lines.
    Item {
        anchors.fill: parent
        clip: true

        // The shapes' triangles have hard edges, so they are drawn into a
        // texture that takes four samples a pixel. Its texels must be the
        // screen's pixels: it would be stretched otherwise, and the lines with
        // it (DevicePixels.whole). A platform without multisampling draws the
        // lines with steps.
        Item {
            objectName: "canvas"
            width: DevicePixels.whole(lines.width, Screen.devicePixelRatio)
            height: DevicePixels.whole(lines.height, Screen.devicePixelRatio)
            layer.enabled: true
            layer.samples: 4

            Repeater {
                model: feeder.lines

                Shape {
                    id: series

                    required property var polylines
                    required property int swatch
                    required property string letter
                    required property bool observed
                    required property bool predicted

                    // The places count upwards from the plot's bottom.
                    y: lines.height
                    // The other renderer has smooth edges of its own, and takes
                    // about ten times as long for a year of samples.
                    preferredRendererType: Shape.GeometryRenderer

                    ShapePath {
                        scale: Qt.size(lines.width, -lines.height)
                        fillColor: "transparent"
                        strokeColor: lines.inkOf(series.letter, series.swatch)
                        strokeWidth: series.observed ? lines.lineWidth : lines.secondaryLineWidth
                        strokeStyle: series.predicted ? ShapePath.DashLine : ShapePath.SolidLine
                        dashPattern: lines.predictedDash
                        // A square or round cap would reach half a line width
                        // into a gap.
                        capStyle: ShapePath.FlatCap
                        // Round joins of this renderer make a dense line three
                        // times as thick as it should be.
                        joinStyle: ShapePath.BevelJoin

                        PathMultiline {
                            paths: series.polylines
                        }
                    }
                }
            }
        }
    }

    Repeater {
        model: feeder.markers

        Rectangle {
            required property real across
            required property real up
            required property int swatch
            required property string letter

            x: across * lines.width - width / 2
            y: (1 - up) * lines.height - height / 2
            width: lines.pointSize
            height: lines.pointSize
            radius: lines.pointSize / 2
            color: lines.inkOf(letter, swatch)
        }
    }
}
