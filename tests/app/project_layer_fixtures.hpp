// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Project layers from IMEDS fixtures, built as Add data builds them, for
// the tests of the layers and of what reads them (search, Details).

#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <string_view>
#include <utility>

#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/test/fixture.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::test::app {

/// The table of IMEDS fixture `fixture`.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> imeds_table(
    std::string_view fixture) {
  auto read = io::read_imeds(test::fixture(fixture), io::ReadContext{});
  REQUIRE(read);
  return std::make_shared<const core::StationTable>(
      std::move(read->value.table));
}

/// A station with a wind of 5 m/s at one time, as a model file has it: its
/// components, 3 to the east and 4 to the south.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> wind_table() {
  const auto component = [](core::Quantity q, double value) {
    return core::Variable{
        .meta = core::SeriesMeta::make(
            {.quantity = q, .unit = core::SpeedUnit::meter_per_second}),
        .per_station = {{core::finite_or_missing(value)}}};
  };
  auto table = core::StationTable::make(
      {component(core::Quantity::wind_u, 3.0),
       component(core::Quantity::wind_v, -4.0)},
      {{core::Time{std::chrono::sys_days{std::chrono::year{2026} / 9 / 1}}}},
      {{.station = {.id = core::StationKey::make("1").value(),
                    .name = {},
                    .location =
                        core::Location::make({.lat = 29, .lon = -90}).value(),
                    .native = {},
                    .source = {}},
        .axis = 0}});
  REQUIRE(table);
  return std::make_shared<const core::StationTable>(*std::move(table));
}

/// Adds IMEDS fixture `fixture` to `projects` as a layer named `name`;
/// its id.
inline view::LayerId add_project(mov::app::ProjectLayerListModel& projects,
                                 std::string_view fixture, QString name) {
  const view::LayerId id = projects.reserve_id();
  auto built = mov::app::build_project_layer(
      id, std::move(name), io::FileType::imeds, imeds_table(fixture));
  REQUIRE(built);
  projects.add(id, *std::move(built));
  return id;
}

}  // namespace mov::test::app
