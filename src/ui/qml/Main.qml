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
        // The map takes the focus from Tab and from a press on it (the
        // PointHandler below; a plain Item's click focus never comes, as
        // the map's handlers take the press), and its keys pan, zoom and
        // reset it (docs/gui-design.md §5.6).
        focusPolicy: Qt.TabFocus
        // A press, or a panel closing after a click, gives the map its focus
        // quietly (QuietFocus): then no focus ring, as on a control.
        onActiveFocusChanged: {
            if (!mapView.activeFocus && QuietFocus.item === mapView)
                QuietFocus.item = null;
        }

        Accessible.role: Accessible.Graphic
        Accessible.name: qsTr("Map")
        Accessible.description: window.appState.mapMarks.mapDescription

        // The arrows pan by a quarter of the view, + and - zoom, and Home
        // resets the view. A key with Ctrl, Alt or Meta is a shortcut's,
        // left to it. The Keyboard shortcuts dialog lists these keys
        // (ShortcutsDialog.mapKeys): keep it in step.
        Keys.onPressed: event => {
            const plain = (event.modifiers & ~(Qt.ShiftModifier | Qt.KeypadModifier)) === 0;
            event.accepted = plain && mapView.mapKey(event.key);
        }

        // Does what map key `key` asks; whether it is one.
        function mapKey(key: int): bool {
            const map = mapView.map;
            const quarterX = Math.round(map.width / 4);
            const quarterY = Math.round(map.height / 4);
            switch (key) {
            case Qt.Key_Left:
                return mapView.panBy(-quarterX, 0);
            case Qt.Key_Right:
                return mapView.panBy(quarterX, 0);
            case Qt.Key_Up:
                return mapView.panBy(0, -quarterY);
            case Qt.Key_Down:
                return mapView.panBy(0, quarterY);
            case Qt.Key_Plus:
            case Qt.Key_Equal:
                mapView.zoomBy(1);
                return true;
            case Qt.Key_Minus:
                mapView.zoomBy(-1);
                return true;
            case Qt.Key_Home:
                mapView.resetView();
                return true;
            }
            return false;
        }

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
        // Where the map was when it last settled (state/camera), at first
        // the home view: the US Gulf and Atlantic coasts.
        map.center: QtPositioning.coordinate(window.appState.mapCamera.startCenter.lat, window.appState.mapCamera.startCenter.lon)
        map.zoomLevel: window.appState.mapCamera.startZoomLevel

        MapLibre.style: StationMapStyle {
            objectName: "stationMapStyle" // found by the bench
            stationLayers: window.appState.stationLayers
            mapSettings: window.appState.mapSettings
            mapMarks: window.appState.mapMarks
            projectLayers: window.appState.projectLayers
            devicePixelRatio: Screen.devicePixelRatio
        }

        // The map pans only from a press it got itself. A surface over the
        // map (a card, a dialog) takes a press on its empty part, but Qt
        // still offers that press to the handlers under it, and MapView's
        // DragHandlers, allowed by default to take a drag over from an item,
        // panned the map under a dragged dialog. Here they take over from no
        // item; on the bare map no item holds the press, so they still pan.
        // (MapView names no handler: they are found among the map's data.)
        function yieldDragsToItems() {
            for (const handler of mapView.map.data) {
                if (handler instanceof DragHandler)
                    handler.grabPermissions = PointerHandler.CanTakeOverFromHandlersOfDifferentType | PointerHandler.ApprovesTakeOverByAnything;
            }
        }

        // MapView's own wheel zoom jumps a whole zoom level in one frame
        // per notch: off, for the glide below. (MapView names no handler.)
        function replaceWheelZoom() {
            for (const handler of mapView.map.data) {
                if (handler instanceof WheelHandler)
                    handler.enabled = false;
            }
        }

        // The wheel and the zoom buttons and keys glide (MapZoomer).
        MapZoomer {
            id: zoomer

            objectName: "mapZoomer"
            map: mapView.map
        }

        // A wheel notch zooms one level about the pointer, as MapView's did,
        // but gliding. Its devices are MapView's: a trackpad's scroll
        // zooms only where Qt tells it from a mouse's (macOS, Wayland);
        // elsewhere a trackpad pinches (MapView's PinchHandler).
        WheelHandler {
            id: wheelZoom

            objectName: "mapWheelZoom"
            acceptedDevices: Qt.platform.pluginName === "cocoa" || Qt.platform.pluginName === "wayland" ? PointerDevice.Mouse | PointerDevice.TouchPad : PointerDevice.Mouse
            onWheel: event => {
                if (event.modifiers !== Qt.NoModifier)
                    return;
                flight.stop();
                zoomer.zoomBy(event.angleDelta.y / 120, mapView.map.mapFromItem(mapView, wheelZoom.point.position));
            }
        }

        // A press on the map focuses it. Only watching (a passive grab):
        // the press still pans or taps.
        PointHandler {
            id: focusOnPress

            acceptedButtons: Qt.AllButtons
            onActiveChanged: {
                if (focusOnPress.active) {
                    QuietFocus.give(mapView, Qt.MouseFocusReason);
                }
            }
        }

        // The keyboard focus ring (§6.4): not for a press's focus; inside
        // the map's edge, as the map fills the window.
        Item {
            objectName: "mapFocusRing"
            anchors.fill: parent
            anchors.margins: Tokens.focusRingWidth
            visible: mapView.activeFocus && QuietFocus.item !== mapView

            FocusRing {}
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
                mapView.flyTo(to, Math.max(mapView.map.zoomLevel, flightStyle.glyphMinZoomLevel));
            }
        }

        Connections {
            target: window.appState.projectLayers

            function onZoomRequested(southWest: geoPoint, northEast: geoPoint) {
                mapView.flyToBox(southWest, northEast);
            }
        }

        // Flies to show the box from `southWest` to `northEast`, clear of
        // the cards' margin; a box of one station at most at the zoom a
        // station's glyph shows from, plus 3.
        function flyToBox(southWest: geoPoint, northEast: geoPoint) {
            const map = mapView.map;
            const center = map.center;
            const zoom = map.zoomLevel;
            const shape = QtPositioning.rectangle(QtPositioning.coordinate(northEast.lat, southWest.lon), QtPositioning.coordinate(southWest.lat, northEast.lon));
            // Fitted at once to read the view that shows it, then flown to
            // from where the map was: no frame is drawn in between.
            map.fitViewportToGeoShape(shape, Tokens.space6 * 4);
            const fitted = map.center;
            const fittedZoom = Math.min(map.zoomLevel, flightStyle.glyphMinZoomLevel + 3);
            map.center = center;
            map.zoomLevel = zoom;
            mapView.flyTo({
                lat: fitted.latitude,
                lon: fitted.longitude
            }, fittedZoom);
        }

        // Flies to `to` at `zoomLevel`, from wherever the map is.
        function flyTo(to: geoPoint, zoomLevel: real) {
            zoomer.stop();
            flight.stop();
            flightCenter.from = mapView.map.center;
            flightCenter.to = QtPositioning.coordinate(to.lat, to.lon);
            flightZoom.from = mapView.map.zoomLevel;
            flightZoom.to = zoomLevel;
            flight.start();
        }

        // Reset view (the button, Home): back to the home view.
        function resetView() {
            mapView.flyTo(window.appState.mapCamera.homeCenter, window.appState.mapCamera.homeZoomLevel);
        }

        // Moves the view `dx`, `dy` pixels east and south; true.
        function panBy(dx: int, dy: int): bool {
            flight.stop();
            mapView.map.pan(dx, dy);
            return true;
        }

        // One zoom level in (1) or out (-1), within the map's range,
        // gliding about the middle.
        function zoomBy(levels: int) {
            flight.stop();
            zoomer.zoomBy(levels, Qt.point(mapView.map.width / 2, mapView.map.height / 2));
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
            const center = mapView.map.center;
            window.appState.mapCamera.setPosition({
                lat: center.latitude,
                lon: center.longitude
            }, mapView.map.zoomLevel);
            mapView.measureScale();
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

        // The ground distance across the scale bar's room, where it sits
        // (§5.6); NaN when an end is off the map.
        function measureScale() {
            const start = scaleBar.mapToItem(mapView.map, scaleBar.roomX, scaleBar.barY);
            const from = mapView.map.toCoordinate(start, false);
            const to = mapView.map.toCoordinate(Qt.point(start.x + scaleBar.room, start.y), false);
            window.appState.mapScale.measure(from.isValid && to.isValid ? from.distanceTo(to) : NaN, scaleBar.room);
        }

        // Once the map is ready, so the first frame has a view (and counts)
        // without a pan; then on every change.
        Component.onCompleted: {
            mapView.yieldDragsToItems();
            mapView.replaceWheelZoom();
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
        anchors.bottom: attributionBox.top
        anchors.bottomMargin: Tokens.space2
        mapSettings: window.appState.mapSettings
        canZoomIn: mapView.map.zoomLevel < mapView.map.maximumZoomLevel
        canZoomOut: mapView.map.zoomLevel > mapView.map.minimumZoomLevel
        onResetRequested: mapView.resetView()
        onZoomInRequested: mapView.zoomBy(1)
        onZoomOutRequested: mapView.zoomBy(-1)
    }

    ScaleBar {
        id: scaleBar

        objectName: "scaleBar"
        anchors.right: mapControls.left
        anchors.rightMargin: Tokens.space3
        anchors.bottom: mapControls.bottom
        mapScale: window.appState.mapScale
        // Measured again when the bar moves (a resized window).
        onXChanged: mapView.measureScale()
        onYChanged: mapView.measureScale()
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
