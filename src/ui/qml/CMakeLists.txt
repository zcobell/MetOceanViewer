# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# QML module "MetOceanViewer". qmlcachegen compiles the files at build time;
# `cmake --build <dir> --target all_qmllint` type-checks them (CI runs it).
# Qt's CMake offers no way to pass qmllint arguments, so .qmllint.ini here
# makes any warning fail the lint. Its C++ is generated apart from the
# foreign registrations of app's types (../qml_types/), which are only
# macros, so mov::warnings is not applied.

# MetOceanViewer.Design: the design system's module (tokens, text controls,
# icons, fonts), which this module's QML imports.
add_subdirectory(design)

qt_add_library(mov_ui_qml STATIC)
qt_add_qml_module(
    mov_ui_qml
    URI ${MOV_QML_MODULE_URI}
    VERSION 1.0
    # The directory must end in the module's URI for qmllint to resolve it.
    OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/qml/${MOV_QML_MODULE_URI}"
    # MapLibre.Location (StationMapStyle.qml), which no target links: its
    # types come from the installed module (cmake/MapLibre.cmake).
    IMPORT_PATH "${MOV_MAPLIBRE_QML_IMPORT_DIR}"
    QML_FILES
        AboutDialog.qml
        AllStationsDialog.qml
        AddDataDialog.qml
        AddDataDropArea.qml
        AddDataPane.qml
        AddFileList.qml
        AlsoHereRow.qml
        AmountField.qml
        BrandMenu.qml
        ClassesDialog.qml
        CardGrowth.qml
        CardHeading.qml
        CardShown.qml
        Command.qml
        CommandRow.qml
        CompareBar.qml
        CompareCandidate.qml
        CompareContent.qml
        CompareHeading.qml
        CompareMemberRow.qml
        CompareMembers.qml
        CompareShown.qml
        ComparisonBlock.qml
        DataButton.qml
        DataPanel.qml
        DetailsFrame.qml
        DetailsPanel.qml
        DrawerMotion.qml
        ExpandedPlot.qml
        ExportCancelled.qml
        ExportDialog.qml
        ExportFileDialog.qml
        FirstRunCard.qml
        FocusReturn.qml
        FormLabel.qml
        HelpMenu.qml
        HwmBandControl.qml
        HwmClassBars.qml
        HwmFields.qml
        HwmHeading.qml
        HwmLegend.qml
        HwmExportButton.qml
        HwmMenu.qml
        HwmPanel.qml
        HwmPlotCard.qml
        HwmPlotHeading.qml
        HwmPlotKeys.qml
        HwmStatistics.qml
        HwmSwatch.qml
        HwmZeroSwitch.qml
        MacMenuBar.qml
        LagsBehind.qml
        LimitFields.qml
        LinkButton.qml
        Main.qml
        MapAttribution.qml
        MapControls.qml
        MapStyleMenu.qml
        MapLayout.qml
        MapPointerArea.qml
        MapStationLabel.qml
        MapZoomer.qml
        MarkedLabel.qml
        MeasuresDialog.qml
        NetworkTree.qml
        NetworkTreeRow.qml
        OwnColorDialog.qml
        PairButton.qml
        PairPopover.qml
        ProjectMenu.qml
        ProjectRow.qml
        QueryBar.qml
        QuitDialog.qml
        RangeButton.qml
        RangePopover.qml
        RecentMenu.qml
        ReleaseNotesDialog.qml
        ReplaceFileDialog.qml
        OutcomeLine.qml
        RenameDialog.qml
        RowMotion.qml
        RunFields.qml
        ScaleBar.qml
        ScatterPlot.qml
        SearchPanel.qml
        SectionHeading.qml
        SessionFileDialog.qml
        SettingsDialog.qml
        Shell.qml
        SeverityIcon.qml
        ShellActions.qml
        ShiftDialog.qml
        ShortcutsDialog.qml
        SidePanel.qml
        StatTile.qml
        StatisticsSection.qml
        StationChoiceList.qml
        StationDisc.qml
        StationHeading.qml
        StationMap.qml
        StationMapStyle.qml
        StationShown.qml
        StationsHereView.qml
        StationsTable.qml
        ToastArea.qml
        ToleranceField.qml
        TopRow.qml
        UnitsButton.qml
        UnitsDialog.qml
        UnsavedDialog.qml
        UnitsField.qml
        chart/CardChart.qml
        chart/ChartGestures.qml
        chart/ChartKeys.qml
        chart/ChartMotion.qml
        chart/ChartLegend.qml
        chart/ChartPane.qml
        chart/ChartTable.qml
        chart/ChartView.qml
        chart/Crosshair.qml
        chart/ExpandedChart.qml
        chart/FadingSnapshot.qml
        chart/GridLines.qml
        chart/LetterColumn.qml
        chart/LetterDisc.qml
        chart/LineDebuts.qml
        chart/LineLayer.qml
        chart/LineSample.qml
        chart/NowLine.qml
        chart/OverviewBrush.qml
        chart/ReadoutCard.qml
        chart/ReadoutValue.qml
        chart/SeriesMark.qml
        chart/SeriesSwatch.qml
        chart/TimeAxis.qml
        chart/ValueLabels.qml
        chart/ZoomKeys.qml
        chart/ZoomPill.qml
    RESOURCES images/app-icon.svg images/mapbox-logo.svg
    # The QML names of app's types (QML_FOREIGN; docs/gui-design.md §3.2).
    # The QML names of the map glue's types (mov_ui_map) and of the line
    # renderer's (mov_ui_chart), likewise.
    SOURCES
        ../qml_types/app_types.hpp
        ../qml_types/chart_types.hpp
        ../qml_types/line_types.hpp
        ../qml_types/map_types.hpp
)
# The generated type registrations include app_types.hpp by its file name.
target_include_directories(mov_ui_qml PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../qml_types")
# One link per QML import (QtQuick, QtQml.Models, QtQuick.Controls,
# QtQuick.Templates, QtLocation, QtPositioning, MetOceanViewer.Design), so
# qmlcachegen and qmllint see their type information. QtQuick.Shapes needs none:
# it comes with Qt Quick, and Qt marks its library's CMake target (Qt6::QuickShapes) internal.
# mov::app: the types app_types.hpp registers, and the metatypes the registrar
# reads them from.
target_link_libraries(
    mov_ui_qml
    PRIVATE
        mov::app
        mov_ui_chart
        mov_ui_map
        mov_ui_design
        Qt6::QmlModels
        Qt6::Quick
        Qt6::QuickControls2
        Qt6::QuickTemplates2
        Qt6::Location
        Qt6::Positioning
)
mov_enforce_layer(mov_ui_qml ui)
mov_enforce_layer(mov_ui_qmlplugin ui)
