// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Controls.Basic
import QtLocation
import QtPositioning
import MetOceanViewer.Design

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
    color: Tokens.surfaceSunken

    // The Basic controls not yet restyled (decision 80; TopBar's Pane)
    // take their colors from the palette. G9 deletes this block when its
    // shell replaces the last of them.
    palette.window: Tokens.surfaceSolid
    palette.windowText: Tokens.textPrimary
    palette.base: Tokens.surfaceSolid
    palette.text: Tokens.textPrimary
    palette.button: Tokens.surfaceSolid
    palette.buttonText: Tokens.textPrimary
    palette.highlight: Tokens.accent
    palette.highlightedText: Tokens.textOnAccent
    palette.mid: Tokens.outline
    palette.placeholderText: Tokens.textTertiary

    // The tokens' inputs, bound once here (docs/gui-design.md §6.1).
    Binding {
        target: Tokens
        property: "dark"
        value: window.appState.appearance.dark
    }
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
    }

    TopBar {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Tokens.space2

        onAboutRequested: aboutDialog.open()
    }

    // Required by the data licenses of the default basemap (basemapStyle).
    Rectangle {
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

    AboutDialog {
        id: aboutDialog
    }
}
