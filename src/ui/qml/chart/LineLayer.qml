// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Shapes
import MetOceanViewer
import MetOceanViewer.Design

// The lines and lone points of one pane of a chart, and nothing else: no
// axis, grid, label or crosshair, and no input (docs/chart-design.md §3.2,
// K6). It draws what `surface` shows, by itself, on each of its frames. The
// layer is the plot: a point lies at the pixel that the surface's ticks and
// crosshair have for its time and value. So the layer's top left corner has to
// stand on a whole device pixel: Qt moves the lines to the nearest one, up to
// half of one from their ticks.
//
// The properties are the interface. How the lines are drawn is this file's and
// src/ui/chart/'s alone.
Item {
    id: lines

    required property ChartSurface surface
    // What to draw of it: the pane in this row of surface.panes, and nothing
    // for a row that is not there, or its overview.
    property int pane: -1
    property bool overview: false
    // The letter of the compared station whose line stands out: wider, and over
    // the others. Empty for none.
    property string highlightedLetter: ""
    // Draws the lines of new data in; null for all of them at once.
    property LineDebuts debuts: null

    // How many lines are drawn now: a series has one more than its gaps.
    readonly property int drawnLines: feeder.lineCount

    LineFeeder {
        id: feeder

        objectName: "feeder"
        surface: lines.surface
        pane: lines.pane
        overview: lines.overview
    }

    // The plot's edges cut the lines.
    Item {
        anchors.fill: parent
        clip: true

        // The shapes' triangles have hard edges, so they are drawn into a
        // texture that takes four samples a pixel. Its texels must be the
        // screen's pixels: it would be stretched otherwise, and the lines with
        // it (DevicePixels.whole). A platform without multisampling draws the
        // lines with steps. Without lines there is no texture, nor once the chart
        // is hidden: Qt leaves a texture in a hidden item out of the picture that
        // fades as the expanded chart closes (Leaving), but not the shapes.
        Item {
            objectName: "canvas"
            width: DevicePixels.whole(lines.width, DevicePixels.ratioOf(lines))
            height: DevicePixels.whole(lines.height, DevicePixels.ratioOf(lines))
            layer.enabled: feeder.lineCount > 0 && lines.visible
            layer.samples: 4

            Repeater {
                model: feeder.lines

                // As much of the line as shows, from the left. Its edge is a
                // scissor's, and the line stays as it is laid out.
                Item {
                    id: series

                    required property var polylines
                    required property chartColor seriesColor
                    required property bool observed
                    required property int linePattern
                    required property int debut

                    readonly property bool highlighted: series.seriesColor.hasLetter && series.seriesColor.letter === lines.highlightedLetter
                    readonly property real share: lines.debuts?.shareOf(series.debut) ?? 1

                    objectName: "seriesReveal"
                    z: series.highlighted ? 1 : 0
                    width: Math.round(series.share * lines.width)
                    height: lines.height
                    clip: series.share < 1

                    Shape {
                        objectName: "series"
                        // The places count upwards from the plot's bottom.
                        y: lines.height
                        // Qt draws only the dashes that are in the item's bounds,
                        // unless they are empty, and every line here is above them.
                        // Otherwise the height would be the path's own: 1 px or
                        // more once a line leaves the plot downwards, and all
                        // its dashes would be gone.
                        height: 0
                        // The other renderer has smooth edges of its own, and takes
                        // about ten times as long for a year of samples.
                        preferredRendererType: Shape.GeometryRenderer

                        ShapePath {
                            scale: Qt.size(lines.width, -lines.height)
                            fillColor: "transparent"
                            strokeColor: Tokens.seriesColor(series.seriesColor)
                            strokeWidth: series.highlighted ? Tokens.chartHighlightLineWidth : series.observed ? Tokens.chartLineWidth : Tokens.chartSecondaryLineWidth
                            strokeStyle: series.linePattern === LinePattern.Solid ? ShapePath.SolidLine : ShapePath.DashLine
                            dashPattern: Tokens.lineDashes[series.linePattern]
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
    }

    Repeater {
        model: feeder.markers

        Rectangle {
            required property real across
            required property real up
            required property chartColor seriesColor
            required property int debut

            visible: across <= (lines.debuts?.shareOf(debut) ?? 1)
            x: across * lines.width - width / 2
            y: (1 - up) * lines.height - height / 2
            width: Tokens.chartPointSize
            height: Tokens.chartPointSize
            radius: Tokens.chartPointSize / 2
            color: Tokens.seriesColor(seriesColor)
        }
    }
}
