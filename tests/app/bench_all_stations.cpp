// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// "Compare all stations" of a run of 5,000 stations, each at a gauge of its
// own: its plan, which the pool makes, what stays on the GUI thread, and how
// long that thread is busy at a time while all are compared.

#include <QElapsedTimer>
#include <QString>
#include <algorithm>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <ranges>
#include <vector>

#include "all_stations_rig.hpp"
#include "mov/app/all_stations_plan.hpp"
#include "mov/app/all_stations_table.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/test/qt_drive.hpp"

namespace {

using mov::test::app::AllStationsRig;
using mov::test::app::at_gauge;
using mov::test::app::test_now;
using namespace std::chrono_literals;

constexpr std::size_t count = 5'000;

[[nodiscard]] std::vector<mov::test::app::RunStationAt> many_places() {
  return mov::core::to_vector(std::views::iota(std::size_t{0}, count) |
                              std::views::transform([](std::size_t i) {
                                return at_gauge(i,
                                                0.001 * static_cast<double>(i));
                              }));
}

}  // namespace

TEST_CASE("a run of 5,000 stations: its plan and its table",
          "[.][benchmark][many_stations]") {
  AllStationsRig rig{many_places(), count};
  const mov::app::AllStationsAsked asked{.inputs = rig.pairs.inputs(),
                                         .run = rig.coast,
                                         .time = {},
                                         .picked = {},
                                         .now = test_now()};
  BENCHMARK("all_stations_plan, on the pool") {
    return mov::app::all_stations_plan(asked);
  };
  rig.open();
  REQUIRE(rig.all.table()->count() == static_cast<int>(count));
  BENCHMARK("sort by another column") {
    rig.all.table()->sortBy(mov::app::AllStationsTable::Column::Distance);
    return rig.all.table()->count();
  };
}

// Its gauges are of a file: between two requests to CO-OPS the application
// leaves 200 ms, and little else would be measured.
TEST_CASE("a run of 5,000 stations is compared",
          "[.][benchmark][many_stations]") {
  const auto places = many_places();
  AllStationsRig rig{places, 1};
  mov::test::app::add_table(rig.projects, mov::test::app::run_at(places),
                            QStringLiteral("My gauges"));
  rig.open();
  REQUIRE(rig.all.table()->count() == static_cast<int>(count));
  QElapsedTimer all;
  all.start();
  rig.all.start();
  QElapsedTimer turn;
  turn.start();
  std::chrono::nanoseconds longest{0};
  // Asked every 10 ms: what is longer is a thread that was busy.
  const bool is_done = mov::test::drive_until(
      [&] {
        const std::chrono::nanoseconds took{turn.nsecsElapsed()};
        longest = std::max(longest, took);
        turn.start();
        rig.time.advance(std::chrono::ceil<std::chrono::milliseconds>(took));
        return not rig.all.running();
      },
      300s);
  INFO(rig.all.statusText().toStdString());
  REQUIRE(is_done);
  CHECK(rig.all.finished());
  WARN("All of " << count << " in " << all.elapsed()
                 << " ms; the longest time between two looks was "
                 << static_cast<double>(longest.count()) / 1e6 << " ms");
}
