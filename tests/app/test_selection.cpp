// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Selection (docs/gui-design.md §1.3, §4.5): one StationRef or none,
// changed() only when it changes, revealRequested() for a selection that
// flies to the station, and kept over a catalog swap, whether or not the
// station is still in the new catalog.

#include <QObject>
#include <catch2/catch_test_macros.hpp>
#include <optional>

#include "catalog_test_support.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using mov::app::Selection;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::ref;
using mov::test::app::Usgs;

}  // namespace

TEST_CASE("a selection changes when another station is selected",
          "[app][selection]") {
  Selection selection;
  int changes = 0;
  QObject::connect(&selection, &Selection::changed, &selection,
                   [&] { ++changes; });
  CHECK(not selection.active());
  CHECK(not selection.station());

  selection.select(ref<Ndbc>("42040"));
  CHECK(changes == 1);
  CHECK(selection.active());
  CHECK(selection.station() == ref<Ndbc>("42040"));

  selection.select(ref<Ndbc>("42040"));  // the same: nothing
  CHECK(changes == 1);
  // The same id of another provider is another station.
  selection.select(ref<Usgs>("USGS-42040"));
  CHECK(changes == 2);

  selection.clear();
  CHECK(changes == 3);
  CHECK(not selection.active());
  selection.clear();  // nothing to clear
  CHECK(changes == 3);
}

TEST_CASE("a selection made away from the map asks to reveal the station",
          "[app][selection]") {
  Selection selection;
  int changes = 0;
  int reveals = 0;
  QObject::connect(&selection, &Selection::changed, &selection,
                   [&] { ++changes; });
  QObject::connect(&selection, &Selection::revealRequested, &selection, [&] {
    // After changed(): current() is the station to fly to.
    CHECK(selection.station() == ref<Ndbc>("42040"));
    ++reveals;
  });

  selection.select(ref<Ndbc>("42040"));  // picked on the map: in place
  CHECK(changes == 1);
  CHECK(reveals == 0);
  // From a list, the same station again: no change, but the map flies to it.
  selection.select(ref<Ndbc>("42040"), Selection::Reveal::fly_to);
  CHECK(changes == 1);
  CHECK(reveals == 1);
  selection.clear();
  selection.select(ref<Ndbc>("42040"), Selection::Reveal::fly_to);
  CHECK(changes == 3);
  CHECK(reveals == 2);
}

TEST_CASE("the selection is kept over a catalog swap", "[app][selection]") {
  // The swap a refresh makes (StationLayers::install); a refresh's own path
  // is in test_catalog_refresher.cpp.
  mov::app::StationLayers layers;
  layers.install<Ndbc>(layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  Selection selection;
  int changes = 0;
  QObject::connect(&selection, &Selection::changed, &selection,
                   [&] { ++changes; });
  selection.select(ref<Ndbc>("ZZZZ1"));
  REQUIRE(changes == 1);
  // The station a selection names: whether it is in the catalog in use.
  const mov::app::ProjectLayerListModel no_projects;
  const auto selected_in_catalog = [&] {
    const auto& current = selection.station();
    return current.has_value() and
           mov::app::facts_of(layers, no_projects, *current).at.has_value();
  };
  REQUIRE(selected_in_catalog());

  // A new catalog without ZZZZ1: the selection stays; only its ring goes.
  layers.install<Ndbc>(layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text(
      "ndbc", "2026-11-01T00:00:00Z",
      R"({"id":"41002","name":"a","lon":-76.3382,"lat":33.3606,"ndbc":{"platform_type":"buoy"}})"))));
  CHECK(changes == 1);
  CHECK(selection.station() == ref<Ndbc>("ZZZZ1"));
  CHECK(not selected_in_catalog());

  // And one with it again: back in the catalog, the selection untouched.
  layers.install<Ndbc>(layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  CHECK(changes == 1);
  CHECK(selected_in_catalog());
}

TEST_CASE("a removed project layer's station is let go", "[app][selection]") {
  Selection selection;
  int changes = 0;
  QObject::connect(&selection, &Selection::changed, &selection,
                   [&] { ++changes; });
  const mov::view::StationRef station = mov::view::ProjectStationRef{
      .layer = mov::view::LayerId{2}, .station = 0};
  selection.select(station);
  // Another layer, or a catalog station: kept.
  selection.forget_layer(mov::view::LayerId{1});
  CHECK(selection.station() == station);
  selection.forget_layer(mov::view::LayerId{2});
  CHECK_FALSE(selection.station().has_value());
  CHECK(changes == 2);
  selection.select(ref<Ndbc>("41002"));
  selection.forget_layer(mov::view::LayerId{2});
  CHECK(selection.station() == ref<Ndbc>("41002"));
}

TEST_CASE("all project layers' stations and marks are let go",
          "[app][selection]") {
  Selection selection;
  const mov::view::LayerId layer{2};
  selection.select(mov::view::StationRef{
      mov::view::ProjectStationRef{.layer = layer, .station = 0}});
  selection.forget_layers();
  CHECK_FALSE(selection.active());
  selection.select(mov::view::HwmRef{.layer = layer, .mark = 7});
  selection.forget_layers();
  CHECK_FALSE(selection.active());
  selection.select(ref<Ndbc>("41002"));
  selection.forget_layers();
  CHECK(selection.station() == ref<Ndbc>("41002"));
}

TEST_CASE("a mark is selected as a station is, and is none",
          "[app][selection]") {
  Selection selection;
  const mov::view::HwmRef mark{.layer = mov::view::LayerId{2}, .mark = 7};
  selection.select(mark);
  CHECK(selection.active());
  CHECK(selection.mark() == mark);
  CHECK_FALSE(selection.station());
  selection.forget_layer(mov::view::LayerId{1});
  CHECK(selection.active());
  selection.forget_layer(mov::view::LayerId{2});
  CHECK_FALSE(selection.active());
}
