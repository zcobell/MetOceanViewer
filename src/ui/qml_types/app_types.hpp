// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The QML names of app's types (docs/gui-design.md §3.2). app's headers carry
// no QML macros, so app and its tests build against Qt Core alone; these
// foreign declarations, compiled into the MetOceanViewer module, register
// them. The type registrar finds the types in mov_app's metatypes
// (qt_extract_metatypes in src/app/CMakeLists.txt).
//
// Exposing another app type to QML:
//  1. In its app header, Q_OBJECT (an object type) or Q_GADGET (a value
//     type). An object type is not final: QML's registration derives from
//     it.
//  2. List the header in mov_app's SOURCES (src/app/CMakeLists.txt):
//     AUTOMOC does not scan include/ by itself, and without moc the type
//     has no metatype for the registrar to find.
//  3. Add a <Name>Foreign struct here: QML_FOREIGN(mov::app::<Name>) with
//     QML_NAMED_ELEMENT and QML_UNCREATABLE for an object type the
//     composition makes, or QML_VALUE_TYPE(<lowerName>) and
//     QML_STRUCTURED_VALUE for a value type.
//  4. A value type's fields are Q_PROPERTY(... MEMBER ... FINAL), and it
//     has operator==, which QML uses to compare values.
//  5. Add a line to a probe in tests/ui/qml/ForeignTypesProbe.qml that uses
//     the type, so qmllint and tests/ui/test_app_types.cpp see it resolve.

#include <QtQmlIntegration/qqmlintegration.h>

#include <QObject>

#include "mov/app/add_data.hpp"
#include "mov/app/all_stations.hpp"
#include "mov/app/all_stations_table.hpp"
#include "mov/app/also_here.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/catalog_refresher.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/comparison_card.hpp"
#include "mov/app/comparison_export.hpp"
#include "mov/app/comparison_models.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/export.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/first_run.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/hwm_breaks.hpp"
#include "mov/app/hwm_card.hpp"
#include "mov/app/hwm_classes_form.hpp"
#include "mov/app/hwm_export.hpp"
#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_options.hpp"
#include "mov/app/hwm_plot_keys.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/hwm_plot_surface.hpp"
#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/hwm_plot_words.hpp"
#include "mov/app/hwm_walk.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/app/map_scale.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/network_tree_list_model.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/pair_picker.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/quit_guard.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/recent_sessions.hpp"
#include "mov/app/release_check.hpp"
#include "mov/app/run_options.hpp"
#include "mov/app/saved_stations.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/session_commands.hpp"
#include "mov/app/settings_page.hpp"
#include "mov/app/shift_form.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/app/station_choices.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/station_search.hpp"
#include "mov/app/stations_here.hpp"
#include "mov/app/units_form.hpp"
#include "mov/app/usgs_key_setting.hpp"
#include "mov/app/view_box.hpp"

namespace mov::ui::qml {

/// The root window's required property (`required property AppState
/// appState`), made by the composition (mov/ui/application.hpp).
struct AppStateForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::AppState)
  QML_NAMED_ELEMENT(AppState)
  QML_UNCREATABLE("Created by the composition")
};

/// Light or dark, and the user's theme (AppState::appearance); Main.qml
/// binds Tokens.dark to it. QML names its themes `Appearance.System`,
/// `Appearance.Light` and `Appearance.Dark`.
struct AppearanceForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::Appearance)
  QML_NAMED_ELEMENT(Appearance)
  QML_UNCREATABLE("Created by the composition")
};

/// The toasts (AppState::notifications), a list model the toast area shows.
struct NotificationListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::NotificationListModel)
  QML_NAMED_ELEMENT(NotificationListModel)
  QML_UNCREATABLE("Created by the composition")
};

/// The catalog station layers: their GeoJSON sources, shown types and the
/// Data panel's rows (AppState::stationLayers).
struct StationLayersForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::StationLayers)
  QML_NAMED_ELEMENT(StationLayers)
  QML_UNCREATABLE("Created by the composition")
};

/// One catalog provider's map source (StationLayers.source(token)).
struct LayerSourceForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::LayerSource)
  QML_NAMED_ELEMENT(LayerSource)
  QML_UNCREATABLE("Created by the composition")
};

/// The Data panel's network tree, a list model (StationLayers::network_tree).
struct NetworkTreeListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::NetworkTreeListModel)
  QML_NAMED_ELEMENT(NetworkTreeListModel)
  QML_UNCREATABLE("Created by the composition")
};

/// What the map shows; the map calls setView (AppState::mapCamera).
struct MapCameraForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::MapCamera)
  QML_NAMED_ELEMENT(MapCamera)
  QML_UNCREATABLE("Created by the composition")
};

/// The map's scale bar; the map calls measure (AppState::mapScale).
struct MapScaleForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::MapScale)
  QML_NAMED_ELEMENT(MapScale)
  QML_UNCREATABLE("Created by the composition")
};

/// The basemap, the tile cache and the sprites' directory
/// (AppState::mapSettings).
struct MapSettingsForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::MapSettings)
  QML_NAMED_ELEMENT(MapSettings)
  QML_UNCREATABLE("Created by the composition")
};

/// The Mapbox token under Settings › Map (AppState::mapbox).
struct MapboxSettingForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::MapboxSetting)
  QML_NAMED_ELEMENT(MapboxSetting)
  QML_UNCREATABLE("Created by the composition")
};

/// The selected station (AppState::selection).
struct SelectionForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::Selection)
  QML_NAMED_ELEMENT(Selection)
  QML_UNCREATABLE("Created by the composition")
};

/// The pointer over the map: taps select, hovers mark (AppState::mapPointer).
struct MapPointerForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::MapPointer)
  QML_NAMED_ELEMENT(MapPointer)
  QML_UNCREATABLE("Created by the composition")
};

/// The selected and hovered stations' rings and labels, and the fly-to
/// (AppState::mapMarks).
struct MapMarksForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::MapMarks)
  QML_NAMED_ELEMENT(MapMarks)
  QML_UNCREATABLE("Created by the composition")
};

/// A marked station as the map reads it (MapMarks::selected, hovered).
struct StationMarkForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::StationMark)
  QML_VALUE_TYPE(stationMark)
  QML_STRUCTURED_VALUE
};

/// The stations that lie on each other, while one is picked
/// (AppState::stationsHere).
struct StationsHereForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::StationsHere)
  QML_NAMED_ELEMENT(StationsHere)
  QML_UNCREATABLE("Created by the composition")
};

/// The other stations at the selected one's place (AppState::alsoHere).
struct AlsoHereForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::AlsoHere)
  QML_NAMED_ELEMENT(AlsoHere)
  QML_UNCREATABLE("Created by the composition")
};

/// The rows of a few stations to choose from (StationsHere::rows).
struct StationChoicesForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::StationChoices)
  QML_NAMED_ELEMENT(StationChoices)
  QML_UNCREATABLE("Created by the composition")
};

/// A time range as the bar's Range field edits it: the selected station's
/// (Query) or the compared stations' (ComparePanel::range).
struct RangeFieldForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::RangeField)
  QML_NAMED_ELEMENT(RangeField)
  QML_UNCREATABLE("Created by the composition")
};

/// The selected high-water mark's card (AppState::hwmCard).
struct HwmCardForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmCard)
  QML_NAMED_ELEMENT(HwmCard)
  QML_UNCREATABLE("Created by the composition")
};

/// The legend's way to the marks (AppState::hwmWalk).
struct HwmWalkForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmWalk)
  QML_NAMED_ELEMENT(HwmWalk)
  QML_UNCREATABLE("Created by the composition")
};

/// A class of high-water marks: its color's place and its size.
struct HwmClassForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmClass)
  QML_VALUE_TYPE(hwmClass)
};

/// A row of a layer's legend (ProjectLayerListModel's `legend`).
struct HwmLegendRowForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmLegendRow)
  QML_VALUE_TYPE(hwmLegendRow)
};

/// The scatter plot of a layer of high-water marks (AppState::hwmPlot).
struct HwmPlotPanelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmPlotPanel)
  QML_NAMED_ELEMENT(HwmPlotPanel)
  QML_UNCREATABLE("Created by the composition")
};
/// Its drawing in the Details card, or expanded.
struct HwmPlotSurfaceForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmPlotSurface)
  QML_NAMED_ELEMENT(HwmPlotSurface)
  QML_UNCREATABLE("Created by its HwmPlotPanel")
};
/// The parts of a scatter plot (hwm_plot_types.hpp).
struct HwmPlotTickForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmPlotTick)
  QML_VALUE_TYPE(hwmPlotTick)
};
struct HwmPlotLinesForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmPlotLines)
  QML_VALUE_TYPE(hwmPlotLines)
};
struct HwmPlotMarkForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmPlotMark)
  QML_VALUE_TYPE(hwmPlotMark)
};
struct HwmPlotDiscsForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmPlotDiscs)
  QML_VALUE_TYPE(hwmPlotDiscs)
};
/// What its lines are, in words.
struct HwmPlotKeysForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmPlotKeys)
  QML_VALUE_TYPE(hwmPlotKeys)
};
/// A row of the statistics beside it.
struct HwmStatisticForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmStatistic)
  QML_VALUE_TYPE(hwmStatistic)
};

/// What can be saved of a layer of marks (AppState::hwmExport). QML names an
/// image's format `HwmExport.Png` and `HwmExport.Pdf`.
struct HwmExportForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmExport)
  QML_NAMED_ELEMENT(HwmExport)
  QML_UNCREATABLE("Created by the composition")
};

/// The limits of error classes as they are typed: the "Classes…" dialog's and
/// Add data's.
struct HwmBreaksForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmBreaks)
  QML_NAMED_ELEMENT(HwmBreaks)
  QML_UNCREATABLE("Created by the composition")
};

/// What the "Classes…" dialog edits (AppState::hwmClassesForm).
struct HwmClassesFormForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmClassesForm)
  QML_NAMED_ELEMENT(HwmClassesForm)
  QML_UNCREATABLE("Created by the composition")
};

/// The query: the Details bar's range, product and datum menus
/// (AppState::query).
struct QueryForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::Query)
  QML_NAMED_ELEMENT(Query)
  QML_UNCREATABLE("Created by the composition")
};

/// The Details card in Compare mode: a row per compared station, the mode and
/// the candidate row (AppState::comparePanel).
struct ComparePanelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ComparePanel)
  QML_NAMED_ELEMENT(ComparePanel)
  QML_UNCREATABLE("Created by the composition")
};

/// The Details panel: the selected station's fetch, series and tiles
/// (AppState::details). QML names its kinds `Details.Ready` and so on.
struct DetailsForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::Details)
  QML_NAMED_ELEMENT(Details)
  QML_UNCREATABLE("Created by the composition")
};

/// How a message about a station's data is marked (Details::severity, the
/// compared stations' rows): `Severity.Info`, `Severity.Warning` and
/// `Severity.Failure`.
namespace severity_foreign {
Q_NAMESPACE
QML_FOREIGN_NAMESPACE(mov::app::Severity)
QML_NAMED_ELEMENT(Severity)
}  // namespace severity_foreign

/// A chart's data or its image as a file, the Details chart's or the
/// comparison's (AppState::exporter). QML names its choices `Export.Csv`,
/// `Export.Shown`, `Export.Window` and so on.
struct ExportForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::Export)
  QML_NAMED_ELEMENT(Export)
  QML_UNCREATABLE("Created by the composition")
};

/// Saving one file at a time, whoever made it ready (AppState::fileSaver).
struct FileSaverForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::FileSaver)
  QML_NAMED_ELEMENT(FileSaver)
  QML_UNCREATABLE("Created by the composition")
};

/// Whether the application may quit (AppState::quitGuard).
struct QuitGuardForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::QuitGuard)
  QML_NAMED_ELEMENT(QuitGuard)
  QML_UNCREATABLE("Created by the composition")
};

/// New, Open, Save, and the question before work is lost
/// (AppState::sessionCommands).
struct SessionCommandsForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::SessionCommands)
  QML_NAMED_ELEMENT(SessionCommands)
  QML_UNCREATABLE("Created by the composition")
};

/// Its question (SessionCommands::question), and the names of its enumerators:
/// `SessionQuestion.SaveFirst`, `SessionQuestion.Quit`.
struct SessionQuestionForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::SessionQuestion)
  QML_VALUE_TYPE(sessionQuestion)
};
namespace session_question_foreign {
Q_NAMESPACE
QML_FOREIGN_NAMESPACE(mov::app::SessionQuestion)
QML_NAMED_ELEMENT(SessionQuestion)
}  // namespace session_question_foreign

/// The sessions opened or saved last (AppState::recentSessions).
struct RecentSessionsForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::RecentSessions)
  QML_NAMED_ELEMENT(RecentSessions)
  QML_UNCREATABLE("Created by the composition")
};
/// A row of RecentSessions::rows.
struct RecentSessionForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::RecentSession)
  QML_VALUE_TYPE(recentSession)
};

/// A menu of the Details bar, a list model (Query::productMenu,
/// Query::datumMenu).
struct MenuListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::MenuListModel)
  QML_NAMED_ELEMENT(MenuListModel)
  QML_UNCREATABLE("Created by the composition")
};

/// The selected station's series, a list model (Details::series).
struct SeriesListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::SeriesListModel)
  QML_NAMED_ELEMENT(SeriesListModel)
  QML_UNCREATABLE("Created by the composition")
};

/// The runs and gauges that Details compares (AppState::comparisonCard).
struct ComparisonCardForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ComparisonCard)
  QML_NAMED_ELEMENT(ComparisonCard)
  QML_UNCREATABLE("Created by the composition")
};

/// What can be saved of it (AppState::comparisonExport).
struct ComparisonExportForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ComparisonExport)
  QML_NAMED_ELEMENT(ComparisonExport)
  QML_UNCREATABLE("Created by the composition")
};

/// Its table and "All measures", list models (ComparisonCard::runs,
/// ComparisonCard::measures).
struct RunRowListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::RunRowListModel)
  QML_NAMED_ELEMENT(RunRowListModel)
  QML_UNCREATABLE("Created by the composition")
};
struct MeasureListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::MeasureListModel)
  QML_NAMED_ELEMENT(MeasureListModel)
  QML_UNCREATABLE("Created by the composition")
};

/// "Compare all stations" of a run (AppState::allStations), and its table, a
/// list model.
struct AllStationsForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::AllStations)
  QML_NAMED_ELEMENT(AllStations)
  QML_UNCREATABLE("Created by the composition")
};
struct AllStationsTableForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::AllStationsTable)
  QML_NAMED_ELEMENT(AllStationsTable)
  QML_UNCREATABLE("Created by the composition")
};

/// The gauges that a run's station can be paired with, a list model
/// (ComparisonCard::pairs).
struct PairPickerForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::PairPicker)
  QML_NAMED_ELEMENT(PairPicker)
  QML_UNCREATABLE("Created by the composition")
};

/// The Details panel's stat tiles, a list model (Details::stats).
struct StatListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::StatListModel)
  QML_NAMED_ELEMENT(StatListModel)
  QML_UNCREATABLE("Created by the composition")
};

/// The station-list refreshes (AppState::catalogRefresher).
struct CatalogRefresherForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::CatalogRefresher)
  QML_NAMED_ELEMENT(CatalogRefresher)
  QML_UNCREATABLE("Created by the composition")
};

/// The first-run card's state (AppState::firstRun).
struct FirstRunForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::FirstRun)
  QML_NAMED_ELEMENT(FirstRun)
  QML_UNCREATABLE("Created by the composition")
};

/// Whether the drawer is open (AppState::sidePanel).
struct SidePanelStateForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::SidePanelState)
  QML_NAMED_ELEMENT(SidePanelState)
  QML_UNCREATABLE("Created by the composition")
};

/// The favorites: the Details header's star (AppState::favorites).
struct FavoritesForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::Favorites)
  QML_NAMED_ELEMENT(Favorites)
  QML_UNCREATABLE("Created by the composition")
};

/// Station search, favorites and recents (AppState::stationSearch).
struct StationSearchForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::StationSearch)
  QML_NAMED_ELEMENT(StationSearch)
  QML_UNCREATABLE("Created by the composition")
};

/// StationSearch's rows.
struct StationListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::StationListModel)
  QML_NAMED_ELEMENT(StationListModel)
  QML_UNCREATABLE("Created by the composition")
};

/// The update check (AppState::releaseCheck): Settings › Updates, the
/// Check for updates command and the update toast's actions.
struct ReleaseCheckForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ReleaseCheck)
  QML_NAMED_ELEMENT(ReleaseCheck)
  QML_UNCREATABLE("Created by the composition")
};

/// The units and time zone (AppState::displaySetting): Settings › Units &
/// time and the quick menu on the chart's units line.
struct DisplaySettingForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::DisplaySetting)
  QML_NAMED_ELEMENT(DisplaySetting)
  QML_UNCREATABLE("Created by the composition")
};

/// The Settings dialog's own values (AppState::settingsPage).
struct SettingsPageForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::SettingsPage)
  QML_NAMED_ELEMENT(SettingsPage)
  QML_UNCREATABLE("Created by the composition")
};

/// The USGS key under Settings › Data sources (AppState::usgsKey).
struct UsgsKeySettingForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::UsgsKeySetting)
  QML_NAMED_ELEMENT(UsgsKeySetting)
  QML_UNCREATABLE("Created by the composition")
};

/// The project layers (AppState::projectLayers): the Data panel's rows and
/// the map's project source.
struct ProjectLayerListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ProjectLayerListModel)
  QML_NAMED_ELEMENT(ProjectLayerListModel)
  QML_UNCREATABLE("Created by the composition")
};

/// A project layer's color, from its model's row to Tokens.layerColor.
struct LayerColorForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::LayerColor)
  QML_VALUE_TYPE(layerColor)
};

/// Which project layer, from its model's row to a dialog and back.
struct LayerKeyForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::LayerKey)
  QML_VALUE_TYPE(layerKey)
};

/// What the dialogs of a project layer's menu edit (AppState::shiftForm and
/// AppState::unitsForm).
struct ShiftFormForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ShiftForm)
  QML_NAMED_ELEMENT(ShiftForm)
  QML_UNCREATABLE("Created by the composition")
};
struct UnitsFormForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::UnitsForm)
  QML_NAMED_ELEMENT(UnitsForm)
  QML_UNCREATABLE("Created by the composition")
};
struct StatedFieldForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::StatedField)
  QML_VALUE_TYPE(statedField)
};

/// Add data (AppState::addData): the drop overlay, the dialog and the
/// file chooser.
struct AddDataForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::AddData)
  QML_NAMED_ELEMENT(AddData)
  QML_UNCREATABLE("Created by the composition")
};

/// Add data's files, with AddFileListModel.Status.
struct AddFileListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::AddFileListModel)
  QML_NAMED_ELEMENT(AddFileListModel)
  QML_UNCREATABLE("Created by the composition")
};

/// The file that Add data's pane shows, and what it asks of a file of marks.
struct SelectedFileForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::SelectedFile)
  QML_NAMED_ELEMENT(SelectedFile)
  QML_UNCREATABLE("Created by the composition")
};
struct HwmOptionsForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::HwmOptions)
  QML_NAMED_ELEMENT(HwmOptions)
  QML_UNCREATABLE("Created by the composition")
};
/// What it asks of an output of ADCIRC.
struct RunOptionsForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::RunOptions)
  QML_NAMED_ELEMENT(RunOptions)
  QML_UNCREATABLE("Created by the composition")
};

/// A position QML hands to the app: `({lat: c.latitude, lon: c.longitude})`.
struct GeoPointForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::GeoPoint)
  QML_VALUE_TYPE(geoPoint)
  QML_STRUCTURED_VALUE
};

/// What the map shows, as the map hands it to MapCamera::setView:
/// `({northWest: c(0, 0), southEast: c(width, height), widthPx: width,
/// heightPx: height})`.
struct ViewBoxForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ViewBox)
  QML_VALUE_TYPE(viewBox)
  QML_STRUCTURED_VALUE
};

}  // namespace mov::ui::qml
