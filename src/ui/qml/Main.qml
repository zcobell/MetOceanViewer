// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Dialogs as Dialogs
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

    // Each basemap service's MapLibre styles, one map type each, in
    // MapSettings.styleUrls' order (docs/gui-design.md §5.1): OpenFreeMap's
    // keyless vector tiles, and Mapbox's with the user's token, loaded
    // asynchronously; offline the map shows only the style's background.
    // The GUI tests and the render self-test set local styles, one per
    // basemap.
    property list<string> basemapStyles: window.appState.mapSettings.styleUrls(MapSettings.OpenFreeMap)
    property list<string> mapboxStyles: window.appState.mapSettings.styleUrls(MapSettings.Mapbox)

    // The map shown: the loader's (StationMap); null for the moment a
    // switch of service makes it again.
    readonly property StationMap mapView: mapLoader.item as StationMap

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

    // The map, made with the shown basemap's service (§5.1). A map's plugin
    // is set once, and the plugin's parameters (the provider, the token,
    // the cache) differ by service, so a switch to or from Mapbox, or a new
    // token, makes the map again. MapSettings shows OpenFreeMap until the
    // token is usable, so a Mapbox map is never made without one.
    Loader {
        id: mapLoader

        objectName: "mapLoader"
        anchors.fill: parent
        sourceComponent: openFreeMapMap

        // What the map was made for.
        property int madeFor: MapSettings.OpenFreeMap
        property string madeWith: ""

        // Makes the map again if its service or token is not the one
        // MapSettings names; later, so the map is not destroyed inside a
        // signal it sent.
        function follow() {
            const settings = window.appState.mapSettings;
            const service = settings.service;
            const token = service === MapSettings.Mapbox ? settings.mapboxToken : "";
            if (service === mapLoader.madeFor && token === mapLoader.madeWith)
                return;
            const hadFocus = window.mapView?.activeFocus ?? false;
            mapLoader.madeFor = service;
            mapLoader.madeWith = token;
            mapLoader.active = false;
            mapLoader.sourceComponent = service === MapSettings.Mapbox ? mapboxMap : openFreeMapMap;
            mapLoader.active = true;
            if (hadFocus)
                QuietFocus.give(window.mapView, Qt.OtherFocusReason);
        }

        Component.onCompleted: mapLoader.follow()

        Connections {
            target: window.appState.mapSettings

            function onBasemapChanged() {
                Qt.callLater(mapLoader.follow);
            }
            function onMapboxTokenChanged() {
                Qt.callLater(mapLoader.follow);
            }
        }
    }

    // OpenFreeMap: keyless; its tiles in the ambient disk cache, whose size
    // applies at the next start (decision 86).
    Component {
        id: openFreeMapMap

        StationMap {
            appState: window.appState
            scaleBar: scaleBar

            plugin: Plugin {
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
        }
    }

    // Mapbox, with the user's token: `mapbox://` URLs go to Mapbox's API
    // with it. Its tiles are kept in memory only, never on disk: Mapbox's
    // terms let a device cache them 30 days at most (§5.1).
    Component {
        id: mapboxMap

        StationMap {
            appState: window.appState
            scaleBar: scaleBar

            plugin: Plugin {
                name: "maplibre"

                PluginParameter {
                    name: "maplibre.api.provider"
                    value: "mapbox"
                }
                PluginParameter {
                    name: "maplibre.api.key"
                    value: window.appState.mapSettings.mapboxToken
                }
                PluginParameter {
                    name: "maplibre.map.styles"
                    value: Array.from(window.mapboxStyles)
                }
                PluginParameter {
                    name: "maplibre.cache.memory"
                    value: true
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
        }
    }

    // Everything but the map (docs/gui-design.md §6.6).
    Shell {
        id: shell

        objectName: "shell" // found by the map-layer tests
        anchors.fill: parent
        appState: window.appState
        focusFallback: window.mapView
        mapBottomInset: attribution.height + 2 * Tokens.space1
        // The native menu bar handles the keys there (decision 102).
        actions.keysInMenuBar: Qt.platform.os === "osx"
        onQuitRequested: Qt.quit()
        onAddFilesRequested: fileChooser.open()
        // Shell.openLink checked it: a page of the project.
        onLinkRequested: link => Qt.openUrlExternally(link)
    }

    // The native menu bar, on macOS only (decision 75).
    menuBar: Loader {
        active: Qt.platform.os === "osx"

        sourceComponent: MacMenuBar {
            actions: shell.actions
        }
    }

    // The map's controls and scale bar at the bottom right (§5.6), over the
    // shell, above the attribution.
    MapControls {
        id: mapControls

        objectName: "mapControls"
        anchors.right: parent.right
        anchors.rightMargin: Tokens.space4
        anchors.bottom: attribution.top
        anchors.bottomMargin: Tokens.space2
        mapSettings: window.appState.mapSettings
        canZoomIn: window.mapView ? window.mapView.map.zoomLevel < window.mapView.map.maximumZoomLevel : false
        canZoomOut: window.mapView ? window.mapView.map.zoomLevel > window.mapView.map.minimumZoomLevel : false
        onResetRequested: window.mapView?.resetView()
        onZoomInRequested: window.mapView?.zoomBy(1)
        onZoomOutRequested: window.mapView?.zoomBy(-1)
    }

    ScaleBar {
        id: scaleBar

        objectName: "scaleBar"
        anchors.right: mapControls.left
        anchors.rightMargin: Tokens.space3
        anchors.bottom: mapControls.bottom
        mapScale: window.appState.mapScale
        // Measured again when the bar moves (a resized window).
        onXChanged: window.mapView?.measureScale()
        onYChanged: window.mapView?.measureScale()
    }

    // Required by the data licenses of the basemap shown, each part a link
    // to its page; Mapbox's terms add its logo, over the map beside them
    // (§5.1).
    MapAttribution {
        id: attribution

        objectName: "attribution"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Tokens.space1
        mapSettings: window.appState.mapSettings
        onLinkRequested: link => Qt.openUrlExternally(link)
    }

    // Add data's file chooser (Shell.addFilesRequested): the platform's
    // where there is one, Qt's own otherwise.
    Dialogs.FileDialog {
        id: fileChooser

        objectName: "fileChooser"
        title: qsTr("Add data")
        fileMode: Dialogs.FileDialog.OpenFiles
        // From view's file kinds table (view::add_name_filters).
        nameFilters: window.appState.addData.nameFilters
        onAccepted: window.appState.addData.addFiles(fileChooser.selectedFiles)
    }
}
