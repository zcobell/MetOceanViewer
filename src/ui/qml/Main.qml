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
    property list<string> openFreeMapStyles: window.appState.mapSettings.styleUrls(MapSettings.OpenFreeMap)
    property list<string> mapboxStyles: window.appState.mapSettings.styleUrls(MapSettings.Mapbox)

    // Why this computer cannot draw the map (mov/ui/map_graphics.hpp), shown in
    // its place; "" if it can. Set as the window is made: MapLibre would end the
    // program with its first frame.
    property string mapProblem: ""

    // The map shown: the loader's (StationMap); null until the basemap is
    // settled, and for the moment a switch of service makes it again.
    readonly property StationMap mapView: mapLoader.item as StationMap

    // The renderer has a GPU (mov/ui/renderer.hpp), set once it is known.
    property bool rendersOnGpu: false
    // Things may move (docs/gui-design.md §6.7). The tests set it.
    property bool motion: window.rendersOnGpu && !window.appState.appearance.reduceMotion

    width: 1280
    height: 800
    minimumWidth: Tokens.windowMinimumWidth
    minimumHeight: Tokens.windowMinimumHeight
    visible: true
    title: {
        const session = window.appState.sessionCommands.title;
        return session === "" ? Application.displayName : `${session} – ${Application.displayName}`;
    }
    color: Tokens.surfaceSunken

    // Every way to quit closes the window first: its button; Qt.quit() (the
    // brand menu, Ctrl+Q), and on macOS the application menu's and the Dock's
    // Quit, whose quit event Qt turns into a close. So here is where unsaved work
    // and an export being saved are asked about.
    onClosing: close => {
        close.accepted = window.appState.quitGuard.requestQuit();
        if (close.accepted)
            return;
        // As the login ends there is no question, and it closes once the session is
        // saved.
        if (window.appState.quitGuard.loginEnding())
            return;
        // The question, or the toast of the save it waits for, is in this window,
        // which may be out of sight.
        if (window.visibility === Window.Minimized)
            window.showNormal();
        window.raise();
        window.requestActivate();
    }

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
    Binding {
        target: Tokens
        property: "motion"
        value: window.motion
    }

    // The map, made with the shown basemap's service (§5.1). A map's plugin
    // is set once, and the plugin's parameters (the provider, the token,
    // the cache) differ by service, so a switch to or from Mapbox, or a new
    // token, makes the map again. MapSettings shows OpenFreeMap until the
    // token is usable, so a Mapbox map is never made without one; at the
    // start it waits (basemapSettled) while a Mapbox pick's token is read,
    // so a start makes one map.
    Loader {
        id: mapLoader

        objectName: "mapLoader"
        anchors.fill: parent
        active: false

        // What the map was made with, as follow() read it: its plugin's
        // parameters read these, which change only between one map and
        // the next, never under a live plugin.
        property int madeFor: MapSettings.OpenFreeMap
        // The Mapbox access token, a secret: never logged. "" for
        // OpenFreeMap.
        property string madeWithSecretToken: ""
        // The service's tiles may be kept on disk (MapSettings.diskCache).
        property bool madeWithDiskCache: true
        // Where the map opens: where the last one was (MapCamera).
        property var openingCenter: ({
                lat: 0,
                lon: 0
            })
        property real openingZoom: 0

        // Makes the map again if its service or token is not the one
        // MapSettings names; later, so the map is not destroyed inside a
        // signal it sent.
        function follow() {
            const settings = window.appState.mapSettings;
            if (!settings.basemapSettled || window.mapProblem !== "")
                return;
            // mapboxToken is "" unless Mapbox is shown.
            if (mapLoader.active && settings.service === mapLoader.madeFor && settings.mapboxToken === mapLoader.madeWithSecretToken)
                return;
            // Read before the old map goes, which may report a view as it
            // does.
            const old = window.mapView;
            const hadFocus = old?.activeFocus ?? false;
            const ringed = QuietFocus.isRinged(old);
            const camera = window.appState.mapCamera;
            const center = camera.openingCenter();
            const zoom = camera.openingZoomLevel();
            // Off first: the old map's plugin reads the made* properties.
            // Off and on also makes Mapbox's map again for a new token,
            // whose component is the same.
            mapLoader.active = false;
            mapLoader.madeFor = settings.service;
            mapLoader.madeWithSecretToken = settings.mapboxToken;
            mapLoader.madeWithDiskCache = settings.diskCache;
            mapLoader.openingCenter = {
                lat: center.lat,
                lon: center.lon
            };
            mapLoader.openingZoom = zoom;
            mapLoader.sourceComponent = settings.service === MapSettings.Mapbox ? mapboxMap : openFreeMapMap;
            mapLoader.active = true;
            // The focus as it was: quiet after a press, with its ring after
            // a key.
            if (hadFocus)
                QuietFocus.give(window.mapView, ringed ? Qt.TabFocusReason : Qt.OtherFocusReason);
        }

        Component.onCompleted: mapLoader.follow()

        Connections {
            target: window.appState.mapSettings

            function onBasemapSettledChanged() {
                Qt.callLater(mapLoader.follow);
            }
            function onBasemapChanged() {
                Qt.callLater(mapLoader.follow);
            }
            function onMapboxTokenChanged() {
                Qt.callLater(mapLoader.follow);
            }
        }
    }

    // OpenFreeMap: keyless; its tiles in the disk cache, whose size applies
    // at the next start (decision 86).
    Component {
        id: openFreeMapMap

        StationMap {
            appState: window.appState
            scaleBar: scaleBar
            mapLayout: shell.mapLayout
            openingCenter: mapLoader.openingCenter
            openingZoom: mapLoader.openingZoom

            plugin: Plugin {
                name: "maplibre"

                // A JavaScript array, which the plugin reads as a list; a
                // string it would split on commas, which a URL may hold.
                PluginParameter {
                    name: "maplibre.map.styles"
                    value: Array.from(window.openFreeMapStyles)
                }
                // The cache from MapSettings.diskCache: in memory, the
                // plugin ignores the directory and keeps nothing on disk.
                PluginParameter {
                    name: "maplibre.cache.memory"
                    value: !mapLoader.madeWithDiskCache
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
    // terms let a device cache them 30 days at most (§5.1;
    // MapSettings.diskCache is false for it).
    Component {
        id: mapboxMap

        StationMap {
            appState: window.appState
            scaleBar: scaleBar
            mapLayout: shell.mapLayout
            openingCenter: mapLoader.openingCenter
            openingZoom: mapLoader.openingZoom

            plugin: Plugin {
                name: "maplibre"

                PluginParameter {
                    name: "maplibre.api.provider"
                    value: "mapbox"
                }
                PluginParameter {
                    name: "maplibre.api.key"
                    value: mapLoader.madeWithSecretToken
                }
                PluginParameter {
                    name: "maplibre.map.styles"
                    value: Array.from(window.mapboxStyles)
                }
                // The cache from MapSettings.diskCache: in memory, the
                // plugin ignores the directory and keeps nothing on disk.
                PluginParameter {
                    name: "maplibre.cache.memory"
                    value: !mapLoader.madeWithDiskCache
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

    // In the map's place where there can be none.
    Column {
        anchors.horizontalCenter: parent.horizontalCenter
        y: parent.height / 5
        width: Math.min(480, parent.width - 2 * Tokens.space4)
        spacing: Tokens.space2
        visible: window.mapProblem !== ""

        TextLabel {
            width: parent.width
            text: qsTr("The map cannot be shown")
            font.pixelSize: Tokens.titleSize
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }
        TextLabel {
            objectName: "mapProblem"
            width: parent.width
            text: window.mapProblem
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }
        TextLabel {
            width: parent.width
            text: qsTr("Everything else works: the search finds stations, and you can add your own data.")
            color: Tokens.textSecondary
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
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
        onStationFileRequested: stationFileChooser.open()
        onOpenSessionRequested: sessionChooser.open()
        onSessionFileRequested: file => sessionFileDialog.choose(file)
        onSaveFileRequested: (file, nameFilter) => exportFileDialog.choose(file, nameFilter)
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

    // The map's controls, at the bottom left for good. After the shell, so over
    // it: no card or toast can cover them.
    MapControls {
        id: mapControls

        objectName: "mapControls"
        x: Tokens.space4
        y: shell.mapLayout.controlsTop
        mapSettings: window.appState.mapSettings
        canZoomIn: window.mapView ? window.mapView.map.zoomLevel < window.mapView.map.maximumZoomLevel : false
        canZoomOut: window.mapView ? window.mapView.map.zoomLevel > window.mapView.map.minimumZoomLevel : false
        onResetRequested: window.mapView?.resetView()
        onZoomInRequested: window.mapView?.zoomBy(1)
        onZoomOutRequested: window.mapView?.zoomBy(-1)
    }

    // Beside the attribution, under Details.
    ScaleBar {
        id: scaleBar

        objectName: "scaleBar"
        anchors.right: attribution.left
        anchors.rightMargin: Tokens.space3
        anchors.bottom: attribution.bottom
        mapScale: window.appState.mapScale
        overImagery: window.appState.mapSettings.imagery
        // Measured again when the bar moves (a resized window, another
        // service's attribution).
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

    // The station file of a run (Shell.stationFileRequested). It has no usual
    // ending.
    Dialogs.FileDialog {
        id: stationFileChooser

        objectName: "stationFileChooser"
        title: qsTr("Station file")
        fileMode: Dialogs.FileDialog.OpenFile
        onAccepted: window.appState.addData.run.chooseStationFile(stationFileChooser.selectedFile)
    }

    // A session to open (Shell.openSessionRequested) and where to save one
    // (Shell.sessionFileRequested).
    Dialogs.FileDialog {
        id: sessionChooser

        objectName: "sessionChooser"
        title: qsTr("Open session")
        fileMode: Dialogs.FileDialog.OpenFile
        nameFilters: window.appState.sessionCommands.nameFilters
        onAccepted: window.appState.sessionCommands.openFile(sessionChooser.selectedFile)
    }
    SessionFileDialog {
        id: sessionFileDialog

        objectName: "sessionFileDialog"
        session: window.appState.sessionCommands
    }

    // The export's (Shell.saveFileRequested).
    ExportFileDialog {
        id: exportFileDialog

        objectName: "exportFileDialog"
        saver: window.appState.fileSaver
    }
}
