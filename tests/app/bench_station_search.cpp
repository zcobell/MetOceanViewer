// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A keystroke in the station search (docs/gui-design.md §4.8): what
// StationSearch::setText costs at 40,000 keys with the favorites full (500)
// and 10 recents, the rows included, against §4.8's 4 ms for doing it on the
// GUI thread. Hidden ("[.][benchmark]"); run by name in a Release build:
//   mov_app_tests "[benchmark][search]"
// The model's signals reach no view here: QML's delegates are not counted.

#include <QString>
#include <array>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "map_pointer_rig.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/saved_stations.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_search.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/must.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/settings.hpp"

namespace {

using namespace std::chrono_literals;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::PointerRig;
namespace view = mov::view;

constexpr std::size_t keys = 40'000;

/// Names made of common words, so one letter matches most of them.
constexpr std::array<std::string_view, 12> words{
    "Grand", "River", "Bay",   "Point",  "Harbor", "Lake",
    "North", "South", "Creek", "Island", "Mobile", "Station"};

[[nodiscard]] std::string station_id(std::size_t i) {
  return std::format("B{:05}", i);
}

/// `keys` NDBC stations across the Gulf and the East coast.
[[nodiscard]] std::string many_stations() {
  std::string stations;
  for (std::size_t i = 0; i < keys; ++i) {
    const std::size_t row = i / 400;  // 400 stations to a row of latitude
    stations += std::format(
        R"({}{{"id":"{}","name":"{} {} {}","lon":{},"lat":{},"ndbc":{{"platform_type":"buoy"}}}})",
        i == 0 ? "" : ",", station_id(i), words[i % words.size()],
        words[(i / words.size()) % words.size()], i,
        -97.0 + static_cast<double>(i % 400) * 0.05,
        25.0 + static_cast<double>(row) * 0.15);
  }
  return stations;
}

[[nodiscard]] view::UserSettings full_lists() {
  view::UserSettings settings;
  for (std::size_t i = 0; i < view::favorites_cap; ++i) {
    settings.remembered.favorites.push_back(mov::test::must(
        view::parse_saved_station("ndbc:" + station_id(i * 79))));
  }
  for (std::size_t i = 0; i < view::recents_cap; ++i) {
    settings.remembered.recents.push_back(mov::test::must(
        view::parse_saved_station("ndbc:" + station_id(i * 3001))));
  }
  return settings;
}

}  // namespace

TEST_CASE("a search keystroke at 40000 keys with 500 favorites",
          "[.][benchmark][app][search]") {
  PointerRig map;
  map.layers.install<Ndbc>(
      layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text("ndbc", many_stations()))));
  map.show();
  map.time.advance(1s);  // a settled map: results by distance, with places
  const mov::test::FakeZones zones{{"UTC"}};
  mov::app::SettingsStore settings{full_lists()};
  const mov::app::DisplaySetting display{settings, zones, map.time};
  mov::app::NotificationListModel notifications{map.time};
  mov::app::Favorites favorites{settings, map.selection, notifications};
  mov::app::StationSearch search{
      mov::app::StationSearchServices{.stations = {.catalogs = map.layers,
                                                   .projects = map.projects,
                                                   .answers = &map.saved},
                                      .selection = map.selection,
                                      .compared = map.compared,
                                      .camera = map.camera,
                                      .display = display,
                                      .settings = settings,
                                      .favorites = favorites}};
  REQUIRE(search.rows()->rows().size() ==
          view::favorites_cap + view::recents_cap);

  // Each pair alternates, so each setText is a change (one keystroke). The
  // worst case first: one letter matches most names.
  for (const auto& [first, second] :
       {std::pair{"a", "e"}, std::pair{"gr", "ri"},
        std::pair{"grand river", "grand rive"}, std::pair{"b0001", "b0002"},
        std::pair{"zzqx", "zzqy"}}) {
    const QString one = QString::fromUtf8(first);
    const QString other = QString::fromUtf8(second);
    bool flip = false;
    BENCHMARK(std::format("setText \"{}\" / \"{}\"", first, second)) {
      flip = not flip;
      search.setText(flip ? one : other);
      return search.resultCount();
    };
  }
}
