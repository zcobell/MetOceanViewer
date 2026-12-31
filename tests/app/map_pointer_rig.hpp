// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The pointer's objects over the Gulf coast's CO-OPS stations and an NDBC
// buoy that overlaps Pensacola's gauge (test_map_pointer.cpp,
// test_map_marks.cpp; docs/gui-design.md §5.3, §5.5).

#include <QPointF>
#include <chrono>

#include "catalog_test_support.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/hover.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/stations_here.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/time.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/map_view.hpp"
#include "mov/view/settings.hpp"

namespace mov::test::app {

/// Pensacola's CO-OPS gauge (mov/test/catalogs.hpp).
inline const core::Location pensacola = location(30.4044, -87.2112);
/// The NDBC buoy "PNSB1", 4.5 px east of Pensacola at style zoom 8 (a
/// pixel is 360 / 131072 degrees of longitude), where a gauge's disc is 5 px in
/// radius: the two discs overlap, but neither lies on the other
/// (view::here_tolerance is 4 px).
inline const core::Location buoy = location(30.4044, -87.19884);

/// A view 800 × 600 px centred on Pensacola at style zoom 8.
inline const MapView gulf_view{
    .centre = pensacola, .zoom = 8, .width = 800, .height = 600};

/// The camera, layers, selection, pointer and compare set, with the map's
/// marks, as AppState wires them; the view is gulf_view once show() is called.
struct PointerRig {
  PointerRig() {
    layers.install<Coops>(layer_of<Coops>(
        catalog_of<Coops>(catalog_text("noaa_coops", four_coops_stations))));
    layers.install<Ndbc>(layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text(
        "ndbc",
        R"({"id":"PNSB1","name":"Pensacola buoy","lon":-87.19884,"lat":30.4044,"ndbc":{"platform_type":"buoy"}})"))));
  }

  void show() { camera.setView(gulf_view.box()); }

  /// Where `at` is on the map, in its pixels.
  [[nodiscard]] static QPointF pixel_of(core::Location at) {
    return gulf_view.pixel_of(at);
  }

  ManualTime time{core::Time{std::chrono::sys_days{
      std::chrono::year{2026} / std::chrono::December / 15}}};
  mov::app::SettingsStore settings{view::UserSettings{}};
  mov::app::MapCamera camera{time, settings};
  mov::app::StationLayers layers;
  mov::app::ProjectLayerListModel projects;
  mov::app::Selection selection;
  FakeZones zones{{"UTC"}};
  mov::app::DisplaySetting display{settings, zones, time};
  mov::app::SavedAnswers saved;
  mov::app::RunPairs pairs{projects, layers};
  mov::app::Query query{selection,
                        {.layers = layers, .pairs = pairs, .saved = saved},
                        time,
                        display};
  mov::app::CompareSet compared{
      query, {.catalogs = layers, .projects = projects, .answers = &saved}};
  mov::app::StationsHere here{
      camera,
      {.catalogs = layers, .projects = projects, .answers = &saved},
      selection,
      compared};
  mov::app::MapPointer pointer{{.camera = camera,
                                .stations = {.catalogs = layers,
                                             .projects = projects,
                                             .answers = &saved},
                                .compared = compared,
                                .selection = selection,
                                .here = here}};
  mov::app::Hover hover{pointer};
  mov::app::MapMarks marks{
      selection,
      hover,
      compared,
      {.catalogs = layers, .projects = projects, .answers = &saved},
      camera};
};

}  // namespace mov::test::app
