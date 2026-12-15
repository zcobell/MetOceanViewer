// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer

// app's types as QML sees them (src/ui/qml_types/app_types.hpp): the object
// type AppState as a required property, and the structured value type
// geoPoint written as a JavaScript object, as the map will hand positions
// to the app.
Item {
    id: probe

    required property AppState appState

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

    width: 10
    height: 10
}
