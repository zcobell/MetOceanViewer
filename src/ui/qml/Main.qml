// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic as Basic
import QtLocation
import QtPositioning
import MapLibre.Location
import MetOceanViewer.Design

// The main window: a full-bleed map with floating controls above it.
Basic.ApplicationWindow {
    id: window

    // The application's view-models (mov::app::AppState), set by the
    // composition (mov/ui/application.hpp) when it loads the window.
    required property AppState appState

    // Every basemap's MapLibre style, one map type each, in
    // MapSettings.styleUrls' order (docs/gui-design.md §5.1): OpenFreeMap's
    // keyless vector tiles, loaded asynchronously; offline the map shows
    // only the style's background. The GUI tests and the render self-test
    // set local styles, one per basemap.
    property list<string> basemapStyles: window.appState.mapSettings.styleUrls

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

        // Read once, when the map is made (a map's plugin is set once): a
        // new tile cache size applies at the next start.
        map.plugin: Plugin {
            name: "maplibre"

            // A JavaScript array, which the plugin reads as a list; a
            // string it would split on commas, which a URL may hold.
            PluginParameter {
                name: "maplibre.map.styles"
                value: Array.from(window.basemapStyles)
            }
            PluginParameter {
                name: "maplibre.cache.directory"
                value: window.appState.mapSettings.tileCacheDirectory
            }
            PluginParameter {
                name: "maplibre.cache.size"
                value: window.appState.mapSettings.tileCacheSize
            }
            PluginParameter {
                name: "maplibre.client.name"
                value: Application.name
            }
            PluginParameter {
                name: "maplibre.client.version"
                value: Application.version
            }
        }
        // The US Gulf and Atlantic coasts.
        map.center: QtPositioning.coordinate(34.0, -83.5)
        map.zoomLevel: 5.1

        MapLibre.style: StationMapStyle {
            objectName: "stationMapStyle" // found by the bench
            stationLayers: window.appState.stationLayers
            mapSettings: window.appState.mapSettings
            mapMarks: window.appState.mapMarks
            devicePixelRatio: Screen.devicePixelRatio
        }

        // Taps and hovers on the stations (§5.5), over the whole map.
        MapPointerArea {
            anchors.fill: parent
            mapPointer: window.appState.mapPointer
        }

        // The names of the hovered and the selected station, the selected
        // on top.
        MapStationLabel {
            objectName: "hoverLabel"
            parent: mapView.map
            mark: window.appState.mapMarks.hovered
        }
        MapStationLabel {
            objectName: "selectionLabel"
            parent: mapView.map
            z: 1
            mark: window.appState.mapMarks.selected
        }

        // A selection made away from the map flies to the station (§5.5),
        // in to at least the zoom where the markers show their glyphs.
        ParallelAnimation {
            id: flight

            CoordinateAnimation {
                id: flightCenter

                target: mapView.map
                property: "center"
                duration: Tokens.durationLong
                easing.type: Easing.InOutQuad
            }
            NumberAnimation {
                id: flightZoom

                target: mapView.map
                property: "zoomLevel"
                duration: Tokens.durationLong
                easing.type: Easing.InOutQuad
            }
        }

        StationStyle {
            id: flightStyle
        }

        Connections {
            target: window.appState.mapMarks

            function onFlyRequested(to: geoPoint) {
                flight.stop();
                flightCenter.from = mapView.map.center;
                flightCenter.to = QtPositioning.coordinate(to.lat, to.lon);
                flightZoom.from = mapView.map.zoomLevel;
                flightZoom.to = Math.max(mapView.map.zoomLevel, flightStyle.glyphMinZoomLevel);
                flight.start();
            }
        }

        // The basemap MapSettings names, once the plugin has listed its map
        // types: a switch reloads the style, and the station layers with it
        // (§5.1).
        function showBasemap() {
            const types = mapView.map.supportedMapTypes;
            const index = window.appState.mapSettings.mapTypeIndex;
            if (index < types.length)
                mapView.map.activeMapType = types[index];
            else if (types.length > 0)
                // The plugin listed fewer styles than MapSettings has.
                console.warn(`basemap ${index} is not among the map's ${types.length} map types`);
        }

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
            mapView.showBasemap();
            if (mapView.map.mapReady)
                mapView.reportView();
        }

        Connections {
            target: window.appState.mapSettings

            function onBasemapChanged() {
                mapView.showBasemap();
            }
        }

        Connections {
            target: mapView.map

            function onSupportedMapTypesChanged() {
                mapView.showBasemap();
            }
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

        objectName: "shell" // found by the map-layer tests
        anchors.fill: parent
        appState: window.appState
        focusFallback: mapView
        mapBottomInset: attributionBox.height + 2 * Tokens.space1
        // The native menu bar handles the keys there (decision 102).
        actions.keysInMenuBar: Qt.platform.os === "osx"
        onQuitRequested: Qt.quit()
        onDocumentationRequested: url => Qt.openUrlExternally(url)
        onLinkRequested: link => Qt.openUrlExternally(link)
    }

    // The native menu bar, on macOS only (decision 75).
    menuBar: Loader {
        active: Qt.platform.os === "osx"

        sourceComponent: MacMenuBar {
            actions: shell.actions
        }
    }

    // Required by the data licenses of the basemap shown.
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
            text: window.appState.mapSettings.attribution
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
        }
    }
}
