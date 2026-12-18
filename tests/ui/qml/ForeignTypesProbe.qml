// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer

// app's types as QML sees them (src/ui/qml_types/app_types.hpp): the object
// type AppState as a required property, its Appearance (with its Theme
// enum) and NotificationListModel, and the structured value type geoPoint
// written as a JavaScript object, kept in a property and passed to a C++
// method, as the map will hand positions to the app.
Item {
    id: probe

    required property AppState appState
    required property PointSink sink
    readonly property NotificationListModel notifications: probe.appState.notifications
    readonly property Appearance appearance: probe.appState.appearance
    readonly property bool dark: probe.appearance.dark
    readonly property bool followsSystem: probe.appearance.theme === Appearance.System

    function chooseDark() {
        probe.appearance.theme = Appearance.Dark;
    }

    property geoPoint home: ({
            lat: 34.0,
            lon: -83.5
        })
    readonly property real homeLatitude: probe.home.lat

    function moveHome(latitude: real, longitude: real) {
        probe.home = {
            lat: latitude,
            lon: longitude
        };
    }

    function tap(latitude: real, longitude: real) {
        probe.sink.tapAt({
            lat: latitude,
            lon: longitude
        });
    }

    // An object without `lon`: the field keeps its default.
    function tapLatitudeOnly(latitude: real) {
        probe.sink.tapAt({
            lat: latitude
        });
    }

    width: 10
    height: 10
}
