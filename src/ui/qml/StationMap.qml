// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtLocation
import QtPositioning
import MapLibre.Location
import MetOceanViewer.Design

// The map and the stations over it (docs/gui-design.md §5.1, §5.5, §5.6),
// made with the `plugin` of a basemap service (Main.qml): a map's plugin is
// set once, so a switch of service makes the map again. It opens where the
// last one was (`openingCenter`, read by Main.qml from MapCamera), and its
// StationMapStyle adds the station layers again. A flight under way when
// the map is made again ends where the map was.
//
// An Item around the MapView, as MapView is one around its Map: MapLibre's
// attached style finds its map only on an item whose class is MapView's or
// on the Map, and this file's class is neither.
Item {
    id: mapView

    // The application's view-models (mov::app::AppState).
    required property AppState appState
    // The window's scale bar, whose room the map measures (§5.6).
    required property ScaleBar scaleBar
    // What the shell's cards cover of the map and leave free
    // (docs/chart-design.md §7.1), where a station is shown.
    required property MapLayout mapLayout
    // The map's plugin, read once, when the map is made.
    required property Plugin plugin
    // Where the map opens ({lat, lon} and a zoom level), read once, when
    // the map is made.
    required property var openingCenter
    required property real openingZoom
    // The map (QtLocation's Map): MapView's.
    property alias map: view.map

    objectName: "mapView" // found by the GUI smoke test
    // The map takes the focus from Tab and from a press on it (the
    // PointHandler below; a plain Item's click focus never comes, as
    // the map's handlers take the press), and its keys pan, zoom and
    // reset it (docs/gui-design.md §5.6).
    focusPolicy: Qt.TabFocus
    // A press, or a panel closing after a click, gives the map its focus
    // quietly (QuietFocus): then no focus ring, as on a control.

    Accessible.role: Accessible.Graphic
    Accessible.name: qsTr("Map")
    Accessible.description: mapView.appState.mapMarks.mapDescription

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

    MapView {
        id: view

        anchors.fill: parent
        map.plugin: mapView.plugin
        // Where the last map was (a switch to or from Mapbox makes the map
        // again, §5.1), at first where it last settled (state/camera), at
        // first the home view: the US Gulf and Atlantic coasts.
        map.center: QtPositioning.coordinate(mapView.openingCenter.lat, mapView.openingCenter.lon)
        map.zoomLevel: mapView.openingZoom

        MapLibre.style: StationMapStyle {
            objectName: "stationMapStyle" // found by the bench
            stationLayers: mapView.appState.stationLayers
            mapSettings: mapView.appState.mapSettings
            mapMarks: mapView.appState.mapMarks
            projectLayers: mapView.appState.projectLayers
            devicePixelRatio: DevicePixels.ratioOf(view)
        }
    }

    // The map pans only from a press that nothing else holds. What lies over
    // the map takes the presses on it, a surface with an item and the chart
    // with a DragHandler, but Qt still offers them to the handlers under it,
    // and MapView's DragHandlers may by default take a drag over from both.
    // (From "handlers of different type", which another DragHandler is as
    // well: Qt compares the names of their classes, and each one that QML
    // gives a property or a signal has a class of its own.) On the bare map
    // nothing holds the press. (MapView names no handler: they are found among
    // the map's data.)
    function takeNoDragOver() {
        for (const handler of mapView.map.data) {
            if (handler instanceof DragHandler)
                handler.grabPermissions &= ~PointerHandler.CanTakeOverFromAnything;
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

    // Runs while a drag moves the map.
    Timer {
        id: handMoves

        objectName: "mapHandMoves"
        interval: Tokens.handRestTime
    }

    // MapView flicks when a drag is let go, with the speed of the hand's last
    // move, however long ago that was. A hand that has come to rest leaves the
    // map where it put it, as on the chart (chart/ChartGestures.qml). MapView
    // names neither its handlers nor the flick. But the end of a pinch starts a
    // flick anew, at the pinch's speed, which is zero while there is none:
    // sending that signal once more ends the drag's flick before its first
    // frame.
    function keepWhereHandRests() {
        let pinch = null;
        for (const handler of mapView.map.data) {
            if (handler instanceof PinchHandler)
                pinch = handler;
        }
        for (const handler of mapView.map.data) {
            if (!(handler instanceof DragHandler) || !handler.xAxis.enabled)
                continue;
            handler.translationChanged.connect(() => handMoves.restart());
            handler.activeChanged.connect(() => {
                if (!handler.active && !handMoves.running && !pinch.active)
                    pinch.activeChanged();
            });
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
        visible: QuietFocus.isRinged(mapView)

        FocusRing {}
        // Over satellite imagery the ring's color alone may be the ground's.
        Rectangle {
            anchors.fill: parent
            visible: mapView.appState.mapSettings.imagery
            color: "transparent"
            border.color: Tokens.surfaceSolid
            border.width: Tokens.focusRingWidth
        }
    }

    // Taps and hovers on the stations (§5.5), over the whole map, and under
    // the labels: the selected station's takes its own.
    MapPointerArea {
        parent: mapView.map
        anchors.fill: parent
        mapPointer: mapView.appState.mapPointer
        stationsHere: mapView.appState.stationsHere
        hovers: !stationsHereView.fannedOut
    }

    // The names of the hovered and the selected station, the selected
    // on top.
    MapStationLabel {
        objectName: "hoverLabel"
        parent: mapView.map
        z: 1
        mark: mapView.appState.mapMarks.hovered
        stationMap: mapView.map
        mapLayout: mapView.mapLayout
    }
    MapStationLabel {
        id: selectionLabel

        objectName: "selectionLabel"
        parent: mapView.map
        z: 2
        visible: selectionLabel.mark.shown && !stationsHereView.fannedOut
        mark: mapView.appState.mapMarks.selected
        stationMap: mapView.map
        mapLayout: mapView.mapLayout
        othersShown: mapView.appState.stationsHere.open
        onOthersRequested: mapView.appState.stationsHere.toggleSelected()
    }

    // The stations that lie on each other, while one is picked.
    StationsHereView {
        id: stationsHereView

        anchors.fill: parent
        here: mapView.appState.stationsHere
        trial: mapView.appState.overlapTrial
        map: mapView.map
        mapLayout: mapView.mapLayout
        label: selectionLabel
        mapItem: mapView
    }

    // A selection made away from the map flies to the station (§5.5),
    // in to at least the zoom where the markers show their glyphs. The zoom
    // comes first: at each step the map holds the center to what the zoom
    // before allows.
    ParallelAnimation {
        id: flight

        NumberAnimation {
            id: flightZoom

            target: mapView.map
            property: "zoomLevel"
            duration: Tokens.durationLong
            easing.type: Easing.InOutQuad
        }
        CoordinateAnimation {
            id: flightCenter

            target: mapView.map
            property: "center"
            duration: Tokens.durationLong
            easing.type: Easing.InOutQuad
        }
    }

    StationStyle {
        id: flightStyle
    }

    Connections {
        target: mapView.appState.mapMarks

        function onFlyRequested(to: geoPoint) {
            const zoom = Math.max(mapView.map.zoomLevel, flightStyle.glyphMinZoomLevel);
            mapView.flyTo(mapView.appState.mapCamera.centerFor(to, mapView.mapLayout.freeMap, zoom - mapView.map.zoomLevel), zoom);
        }
    }

    // A station picked on the map stays where it is (§5.5), unless the
    // Details card it opens or the controls beside that cover it: then the
    // map pans once, by the least that shows it (decision N6 of
    // docs/chart-design.md §11.3). The card may cover it later, when it
    // grows with the station's data.
    //
    // Whether the selected station was tapped and stands where it was: until
    // the map moves, by the user or by that pan, or another is selected.
    property bool tapStands: false
    // The card changed, or its station: to be judged in the next frame, when
    // the card has its new content's height (a Layout's follows the content
    // only then) and the map its new size.
    property bool judgeTap: false

    function uncoverTapped() {
        const selected = mapView.appState.mapMarks.selected;
        if (!mapView.tapStands || !selected.shown)
            return;
        const place = mapView.map.fromCoordinate(QtPositioning.coordinate(selected.at.lat, selected.at.lon), false);
        if (!mapView.mapLayout.covers(place))
            return;
        mapView.tapStands = false;
        mapView.flyTo(mapView.appState.mapCamera.nearestCenterFor(selected.at, mapView.mapLayout.markRoom), mapView.map.zoomLevel);
    }

    // The user has the map: a flight or a glide under way stops.
    function showTapped() {
        zoomer.stop();
        flight.stop();
        mapView.tapStands = true;
        mapView.judgeTap = true;
        // A tap on the station selected already may change nothing else.
        mapView.Window.window.requestUpdate();
    }

    Connections {
        target: mapView.appState.mapPointer

        function onStationTapped() {
            mapView.showTapped();
        }
    }

    Connections {
        target: mapView.appState.stationsHere

        function onChosen() {
            mapView.showTapped();
        }
        // The map stands still under them, also when the card grows now.
        function onOpenChanged() {
            if (mapView.appState.stationsHere.open)
                mapView.tapStands = false;
        }
        function onZoomRequested(southWest: geoPoint, northEast: geoPoint) {
            mapView.flyToBox(southWest, northEast);
        }
    }

    // Before stationTapped, for a tap (MapPointer).
    Connections {
        target: mapView.appState.selection

        function onChanged() {
            mapView.tapStands = false;
        }
    }

    Connections {
        target: mapView.mapLayout

        function onDetailsHeightChanged() {
            mapView.judgeTap = mapView.tapStands;
        }
    }

    // After the frame's layouts, before it is drawn.
    Connections {
        target: mapView.Window.window
        enabled: mapView.judgeTap

        function onAfterAnimating() {
            mapView.judgeTap = false;
            mapView.uncoverTapped();
        }
    }

    Connections {
        target: mapView.appState.projectLayers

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
        mapView.flyTo(mapView.appState.mapCamera.homeCenter, mapView.appState.mapCamera.homeZoomLevel);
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
        const index = mapView.appState.mapSettings.mapTypeIndex;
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
        mapView.appState.mapCamera.setPosition({
            lat: center.latitude,
            lon: center.longitude
        }, mapView.map.zoomLevel);
        mapView.measureScale();
        const nw = mapView.map.toCoordinate(Qt.point(0, 0), false);
        const se = mapView.map.toCoordinate(Qt.point(mapView.map.width, mapView.map.height), false);
        mapView.appState.mapCamera.setView({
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
        const start = mapView.scaleBar.mapToItem(mapView.map, mapView.scaleBar.roomX, mapView.scaleBar.barY);
        const from = mapView.map.toCoordinate(start, false);
        const to = mapView.map.toCoordinate(Qt.point(start.x + mapView.scaleBar.room, start.y), false);
        mapView.appState.mapScale.measure(from.isValid && to.isValid ? from.distanceTo(to) : NaN, mapView.scaleBar.room);
    }

    // Once the map is ready, so the first frame has a view (and counts)
    // without a pan; then on every change.
    Component.onCompleted: {
        mapView.takeNoDragOver();
        mapView.replaceWheelZoom();
        mapView.keepWhereHandRests();
        mapView.showBasemap();
        if (mapView.map.mapReady)
            mapView.reportView();
    }

    Connections {
        target: mapView.appState.mapSettings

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
        // The map moved: the tapped station is no longer where it was.
        function onCenterChanged() {
            mapView.tapStands = false;
            mapView.reportView();
        }
        function onZoomLevelChanged() {
            mapView.tapStands = false;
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
