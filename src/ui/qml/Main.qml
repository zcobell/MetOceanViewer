// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Controls.Basic
import QtLocation
import QtPositioning

// The main window: a full-bleed map with floating controls above it.
ApplicationWindow {
    id: window

    // The application's view-models (mov::app::AppState), set by the
    // composition (mov/ui/application.hpp) when it loads the window.
    required property AppState appState

    // MapLibre style URL. The default is OpenFreeMap "liberty": keyless
    // OpenStreetMap vector tiles, loaded asynchronously; offline
    // the map stays empty. The attribution label below belongs to this
    // basemap and must change with it. Settings will offer others; the GUI
    // test sets a local style.
    property string basemapStyle: "https://tiles.openfreemap.org/styles/liberty"

    width: 1280
    height: 800
    visible: true
    title: Application.displayName
    color: Theme.background

    palette.window: Theme.surface
    palette.windowText: Theme.text
    palette.base: Theme.surface
    palette.text: Theme.text
    palette.button: Theme.surface
    palette.buttonText: Theme.text
    palette.highlight: Theme.accent
    palette.mid: Theme.border
    palette.placeholderText: Theme.textMuted

    MapView {
        id: mapView

        objectName: "mapView" // found by the GUI smoke test
        anchors.fill: parent

        map.plugin: Plugin {
            name: "maplibre"

            PluginParameter {
                name: "maplibre.map.styles"
                value: window.basemapStyle
            }
        }
        // The US Gulf and Atlantic coasts.
        map.center: QtPositioning.coordinate(34.0, -83.5)
        map.zoomLevel: 5.1

        // What the map shows, for the in-view counts and the pointer
        // (docs/gui-design.md §5.4): its corner coordinates and its size.
        function reportView() {
            const nw = mapView.map.toCoordinate(Qt.point(0, 0), false);
            const se = mapView.map.toCoordinate(Qt.point(mapView.map.width, mapView.map.height), false);
            window.appState.mapCamera.setView({
                northWest: {
                    lat: nw.latitude,
                    lon: nw.longitude
                },
                southEast: {
                    lat: se.latitude,
                    lon: se.longitude
                },
                widthPx: mapView.map.width,
                heightPx: mapView.map.height
            });
        }

        // Once the map is ready, so the first frame has a view (and counts)
        // without a pan; then on every change.
        Component.onCompleted: {
            if (mapView.map.mapReady)
                mapView.reportView();
        }

        Connections {
            target: mapView.map

            function onMapReadyChanged() {
                if (mapView.map.mapReady)
                    mapView.reportView();
            }
            function onCenterChanged() {
                mapView.reportView();
            }
            function onZoomLevelChanged() {
                mapView.reportView();
            }
            function onWidthChanged() {
                mapView.reportView();
            }
            function onHeightChanged() {
                mapView.reportView();
            }
        }
    }

    TopBar {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Theme.spacing

        onAboutRequested: aboutDialog.open()
    }

    // Required by the data licenses of the default basemap (basemapStyle).
    Label {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacing / 2
        padding: Theme.spacing / 2
        text: "© OpenFreeMap © OpenMapTiles © OpenStreetMap contributors"
        color: Theme.textMuted
        font.pixelSize: Theme.smallFontSize
        background: Rectangle {
            color: Theme.surface
            opacity: 0.8
            radius: Theme.radius / 2
        }
    }

    AboutDialog {
        id: aboutDialog
    }
}
