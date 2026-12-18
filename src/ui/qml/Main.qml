// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic as Basic
import QtLocation
import QtPositioning
import MetOceanViewer.Design

// The main window: a full-bleed map with floating controls above it.
Basic.ApplicationWindow {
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
    minimumWidth: Tokens.windowMinimumWidth
    minimumHeight: Tokens.windowMinimumHeight
    visible: true
    title: Application.displayName
    color: Tokens.surfaceSunken

    // The tokens' inputs, bound once here (docs/gui-design.md §6.1).
    Binding {
        target: Tokens
        property: "dark"
        value: window.appState.appearance.dark
    }
    // No test sets the platform's contrast preference (Qt has no setter);
    // the controls' tests set Tokens.highContrast directly.
    Binding {
        target: Tokens
        property: "highContrast"
        value: Application.styleHints.accessibility.contrastPreference === Qt.HighContrast
    }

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

    // Everything but the map (docs/gui-design.md §6.6).
    Shell {
        id: shell

        anchors.fill: parent
        appState: window.appState
        focusFallback: mapView
        mapBottomInset: attributionBox.height + 2 * Tokens.space1
        // The native menu bar handles the keys there (decision 102).
        actions.keysInMenuBar: Qt.platform.os === "osx"
        onQuitRequested: Qt.quit()
        onDocumentationRequested: url => Qt.openUrlExternally(url)
    }

    // The native menu bar, on macOS only (decision 75).
    menuBar: Loader {
        active: Qt.platform.os === "osx"

        sourceComponent: MacMenuBar {
            actions: shell.actions
        }
    }

    // Required by the data licenses of the default basemap (basemapStyle).
    Rectangle {
        id: attributionBox

        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Tokens.space1
        implicitWidth: attribution.implicitWidth + 2 * Tokens.space1
        implicitHeight: attribution.implicitHeight + 2 * Tokens.space1
        color: Tokens.surfaceSolid
        opacity: Tokens.mapOverlayOpacity
        radius: Tokens.radiusSmall

        TextLabel {
            id: attribution

            anchors.centerIn: parent
            text: "© OpenFreeMap © OpenMapTiles © OpenStreetMap contributors"
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
        }
    }
}
