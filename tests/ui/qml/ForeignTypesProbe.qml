// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer

// app's types as QML sees them (src/ui/qml_types/app_types.hpp): the object
// type AppState as a required property, its view-models (Appearance with its
// Theme enum among them), and the structured value types geoPoint (written as
// a JavaScript object, kept in a property and passed to a C++ method, as the
// map will hand positions to the app) and viewBox (geoPoints inside, passed
// to MapCamera.setView as the map does).
Item {
    id: probe

    required property AppState appState
    required property PointSink sink
    readonly property NotificationListModel notifications: probe.appState.notifications
    readonly property StationLayers stationLayers: probe.appState.stationLayers
    readonly property NetworkTreeListModel networkRows: probe.stationLayers.networkTree
    readonly property LayerSource usgsSource: probe.stationLayers.source("usgs")
    readonly property bool noSuchSource: probe.stationLayers.source("bom") === null
    readonly property MapCamera mapCamera: probe.appState.mapCamera
    readonly property MapScale mapScale: probe.appState.mapScale
    readonly property MapSettings mapSettings: probe.appState.mapSettings
    readonly property int basemap: probe.mapSettings.mapTypeIndex
    readonly property MapboxSetting mapbox: probe.appState.mapbox
    readonly property bool mapboxUnread: probe.mapbox.state === MapboxSetting.Unknown
    readonly property Selection selection: probe.appState.selection
    readonly property CatalogRefresher catalogRefresher: probe.appState.catalogRefresher
    readonly property bool selectionActive: probe.selection.active
    readonly property MapPointer mapPointer: probe.appState.mapPointer
    readonly property bool overStation: probe.mapPointer.overStation
    readonly property MapMarks mapMarks: probe.appState.mapMarks
    readonly property stationMark selectedMark: probe.mapMarks.selected
    readonly property bool selectedMarkShown: probe.selectedMark.shown
    readonly property StationsHere stationsHere: probe.appState.stationsHere
    readonly property StationChoices choices: probe.stationsHere.rows
    readonly property flyOutLayout noFlyOut: probe.stationsHere.flyOut(Qt.point(0, 0), Qt.rect(0, 0, 0, 0))
    readonly property bool fliesOut: probe.noFlyOut.fits
    readonly property AlsoHere alsoHere: probe.appState.alsoHere
    readonly property OverlapTrial overlapTrial: probe.appState.overlapTrial
    readonly property bool trialOfList: probe.overlapTrial.version === OverlapTrial.List && probe.overlapTrial.opensOn === OverlapTrial.SecondClick
    readonly property ShiftForm shiftForm: probe.appState.shiftForm
    readonly property UnitsForm unitsForm: probe.appState.unitsForm
    readonly property bool noForms: !probe.shiftForm.active && !probe.unitsForm.active
    readonly property Query query: probe.appState.query
    readonly property RangeField range: probe.query
    readonly property list<string> rangeNames: probe.query.rangeNames
    readonly property MenuListModel productMenu: probe.query.productMenu
    readonly property int productMenuTotal: probe.productMenu.total
    readonly property ComparePanel comparePanel: probe.appState.comparePanel
    readonly property string compareCount: `${probe.comparePanel.count} of ${probe.comparePanel.capacity}`
    readonly property bool comparing: probe.comparePanel.comparing
    readonly property Chart compareChart: probe.comparePanel.chart
    readonly property RangeField compareRange: probe.comparePanel.range
    readonly property string compareMeasure: probe.comparePanel.measureNames[probe.comparePanel.measureIndex] ?? ""
    readonly property int problemRow: ComparePanel.Problem
    readonly property int retryAction: ComparePanel.Retry
    readonly property Details details: probe.appState.details
    readonly property bool detailsEmpty: probe.details.kind === Details.Empty
    readonly property bool nothingFailed: probe.details.severity === Severity.Info
    readonly property SeriesListModel series: probe.details.series
    readonly property StatListModel stats: probe.details.stats
    readonly property Export exporter: probe.appState.exporter
    readonly property bool exporting: probe.exporter.busy
    readonly property string csvRefusal: probe.exporter.refusal(Export.Station, Export.Csv, Export.Shown, Export.Whole)
    readonly property bool refreshing: probe.catalogRefresher.refreshing
    readonly property FirstRun firstRun: probe.appState.firstRun
    readonly property bool firstRunShown: probe.firstRun.shown
    readonly property Favorites favorites: probe.appState.favorites
    readonly property bool selectedIsFavorite: probe.favorites.selectedIsFavorite
    readonly property StationSearch stationSearch: probe.appState.stationSearch
    readonly property StationListModel stationRows: probe.stationSearch.rows
    readonly property ProjectLayerListModel projectLayers: probe.appState.projectLayers
    readonly property int projectCount: probe.projectLayers.count
    readonly property AddData addData: probe.appState.addData
    readonly property AddFileListModel addFiles: probe.addData.files
    readonly property bool addDataOpen: probe.addData.dialogOpen
    readonly property int addedStatus: AddFileListModel.Added
    readonly property SelectedFile selectedFile: probe.addData.selected
    readonly property bool asksForMarks: (probe.addData.marks as MarksOptions).active
    readonly property bool asksForRun: (probe.addData.run as RunOptions).active
    readonly property Appearance appearance: probe.appState.appearance
    readonly property bool dark: probe.appearance.dark
    readonly property bool followsSystem: probe.appearance.theme === Appearance.System

    function chooseDark() {
        probe.appearance.theme = Appearance.Dark;
    }

    function noRange(): bool {
        return probe.range.setCustomRange(0, 0) === RangeField.EmptyOrInverted;
    }

    function compare() {
        probe.comparePanel.comparing = true;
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

    // The view of a map whose corners are these, as the map reports it.
    function showView(north: real, west: real, south: real, east: real, width: real, height: real) {
        probe.mapCamera.setView({
            northWest: {
                lat: north,
                lon: west
            },
            southEast: {
                lat: south,
                lon: east
            },
            widthPx: width,
            heightPx: height
        });
    }

    width: 10
    height: 10
}
