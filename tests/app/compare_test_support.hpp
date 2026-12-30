// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the compare set's and the compare panel's tests share: a set over a
// query, the catalogs and the project layers, and stations to put in it.

#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace mov::test::app {

/// Texts as std::string, which a failed CHECK prints.
using Lines = std::vector<std::string>;

/// The six slots, 'A' to 'F'.
[[nodiscard]] inline view::CompareSlot slot(char letter) {
  return must(view::CompareSlot::make(static_cast<std::size_t>(letter - 'A')));
}

[[nodiscard]] inline view::StationRef pensacola() {
  return ref<Coops>("8729840");
}
[[nodiscard]] inline view::StationRef panama_city() {
  return ref<Coops>("8729108");
}
[[nodiscard]] inline view::StationRef river() {
  return ref<Usgs>("USGS-01646500");
}
/// Buoys no catalog lists: a member needs none.
[[nodiscard]] inline view::StationRef buoy(int n) {
  return ref<Ndbc>(std::to_string(42000 + n));
}
/// The first station of project layer `layer`, or the one at `station`.
[[nodiscard]] inline view::StationRef in_layer(view::LayerId layer,
                                               std::uint32_t station = 0) {
  return view::ProjectStationRef{.layer = layer, .station = station};
}

/// A compare set and what it reads. Nothing tells it of a removed layer: a
/// test does, or connects it as AppState does.
struct CompareRig {
  /// Adds `station`, which must be let in; its slot's letter.
  char add(const view::StationRef& station) {
    REQUIRE(set.place_for(station).has_value());
    set.add(station);
    return must(set.slot_of(station)).letter();
  }
  /// The member in slot `letter`, which must be taken.
  [[nodiscard]] mov::app::Member member(char letter) const {
    return must(set.members()[slot(letter).index()]);
  }
  void remove(char letter) { set.remove(member(letter).id); }
  /// Six buoys, A to F.
  void fill() {
    for (const int n : {1, 2, 3, 4, 5, 6}) {
      add(buoy(n));
    }
  }
  /// The letters of the slots taken, "ACD".
  [[nodiscard]] std::string letters() const {
    std::string out;
    for (const char letter : {'A', 'B', 'C', 'D', 'E', 'F'}) {
      if (set.members()[slot(letter).index()]) {
        out += letter;
      }
    }
    return out;
  }
  void install_coops() {
    layers.install<Coops>(layer_of<Coops>(coops_stations()));
  }
  view::LayerId add_layer(QString name) {
    return add_project(projects, "io/imeds/msl_small.imeds", std::move(name));
  }

  mov::test::ManualTime time{mid_november()};
  mov::test::FakeZones zones{{"UTC"}};
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  mov::app::DisplaySetting display{settings, zones, time};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  mov::app::ProjectLayerListModel projects;
  mov::app::SavedAnswers saved;
  mov::app::RunPairs pairs{projects, layers};
  mov::app::Query query{selection,
                        {.layers = layers, .pairs = pairs, .saved = saved},
                        time,
                        display};
  mov::app::CompareSet set{
      query, {.catalogs = layers, .projects = projects, .answers = &saved}};
};

}  // namespace mov::test::app
