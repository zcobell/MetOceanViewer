// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Why Details drops a replaced display on the pool (docs/chart-design.md
// §5.1): the time to free a year of minutes, a pair with its residual, made
// on the pool and dropped on this thread. Hidden; by name:
//   mov_app_tests "[benchmark][displayed]"

#include <QFuture>
#include <QString>
#include <QThreadPool>
#include <QTimeZone>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "mov/app/displayed.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/file_type.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
namespace core = mov::core;

constexpr std::size_t minutes = 525'600;

/// Two stations, each with a year of observed and predicted levels.
[[nodiscard]] std::shared_ptr<const mov::app::StationContent> year_layer() {
  core::TimeAxis times;
  core::Column observed;
  core::Column predicted;
  const core::Time t0{std::chrono::sys_days{std::chrono::year{2025} / 1 / 1}};
  for (std::size_t i = 0; i < minutes; ++i) {
    times.push_back(t0 + std::chrono::minutes{i});
    observed.push_back(
        core::finite_or_missing(static_cast<double>(i % 997) / 500.0));
    predicted.push_back(
        core::finite_or_missing(static_cast<double>(i % 991) / 500.0));
  }
  const auto meta = [](core::Quantity q) {
    auto at_mllw =
        core::SeriesMeta::make({.quantity = q, .unit = core::LengthUnit::meter})
            .assume_datum(core::VerticalDatum::mllw);
    REQUIRE(at_mllw.has_value());
    return *std::move(at_mllw);
  };
  const auto row = [](const char* id) {
    return core::StationRow{
        .station =
            {.id = core::StationKey::make(id).value(),
             .name = core::StationText::make(id).value(),
             .location =
                 core::Location::make({.lat = 29.0, .lon = -90.0}).value(),
             .native = std::nullopt,
             .source = std::nullopt},
        .axis = 0};
  };
  auto table = core::StationTable::make(
      {{.meta = meta(core::Quantity::water_level),
        .per_station = {observed, observed}},
       {.meta = meta(core::Quantity::water_level_prediction),
        .per_station = {predicted, predicted}}},
      {std::move(times)}, {row("a"), row("b")});
  REQUIRE(table.has_value());
  auto layer = mov::app::build_station_content(
      mov::view::LayerId{1}, mov::io::FileType::imeds,
      std::make_shared<const core::StationTable>(*std::move(table)));
  REQUIRE(layer.has_value());
  return *layer;
}

}  // namespace

TEST_CASE("a year pair's display dropped on this thread",
          "[.][benchmark][displayed]") {
  const auto layer = year_layer();
  using Shown = std::shared_ptr<const mov::app::Displayed>;
  Shown current;
  std::vector<double> drops;
  for (int i = 0; i < 21; ++i) {
    const mov::app::Derivation wanted{
        .source = mov::test::app::series_as_read(layer, 0),
        .inputs = {.units = i % 2 == 0 ? core::UnitSystem::metric
                                       : core::UnitSystem::english,
                   .column = std::nullopt}};
    QFuture<Shown> made =
        QtConcurrent::run(QThreadPool::globalInstance(), [wanted]() -> Shown {
          return std::make_shared<const mov::app::Displayed>(
              mov::app::derive_display(
                  wanted,
                  {.owner =
                       mov::view::ProjectStationRef{
                           .layer = mov::view::LayerId{1}, .station = 0},
                   .requested = {},
                   .zone = QTimeZone::utc(),
                   .now = {}}));
        });
    REQUIRE(mov::test::drive_until([&] { return made.isFinished(); }, 60s));
    Shown next = mov::providers::take_finished(made);
    REQUIRE(next->series().series.size() == 3);
    const auto start = Clock::now();
    current = std::move(next);  // frees the one before, as install() does
    const auto end = Clock::now();
    if (i > 0) {
      drops.push_back(
          std::chrono::duration<double, std::milli>(end - start).count());
    }
  }
  // Most drops only return blocks to the allocator; the slow ones return
  // memory to the system.
  std::ranges::sort(drops);
  WARN(std::format("dropped in {:.2f} ms (median), {:.2f} ms (the slowest)",
                   drops[drops.size() / 2], drops.back()));
}
