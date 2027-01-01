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
#include <functional>
#include <ranges>
#include <variant>
#include <vector>

#include "all_stations_rig.hpp"
#include "mov/app/all_stations_plan.hpp"
#include "mov/app/all_stations_table.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/pair_fetch.hpp"
#include "mov/app/pair_question.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/test/qt_drive.hpp"
#include "run_pair_support.hpp"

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

/// How long `work` keeps the GUI thread.
[[nodiscard]] double ms_of(const std::function<void()>& work) {
  QElapsedTimer took;
  took.start();
  work();
  return static_cast<double>(took.nsecsElapsed()) / 1e6;
}

/// The longest time that the GUI thread was busy until `is_over`: asked every
/// 10 ms, which are in it.
[[nodiscard]] double longest_turn_ms(AllStationsRig& rig,
                                     const std::function<bool()>& is_over) {
  QElapsedTimer turn;
  turn.start();
  std::chrono::nanoseconds longest{0};
  const bool is_done = mov::test::drive_until(
      [&] {
        const std::chrono::nanoseconds took{turn.nsecsElapsed()};
        longest = std::max(longest, took);
        turn.start();
        rig.time.advance(std::chrono::ceil<std::chrono::milliseconds>(took));
        return is_over();
      },
      300s);
  REQUIRE(is_done);
  return static_cast<double>(longest.count()) / 1e6;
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

// Their gauges are CO-OPS's, and the open session has a hundred answers: what
// the dialog counts anew with each change. CO-OPS is asked five times a second
// at most, so a part of them has to do.
TEST_CASE("a run of 5,000 stations at a network's gauges",
          "[.][benchmark][many_stations]") {
  AllStationsRig rig{many_places(), count};
  rig.select(mov::test::app::station_of_run(rig.run));
  REQUIRE(rig.until([&rig] {
    return std::holds_alternative<mov::app::Ready>(rig.details.state());
  }));
  const auto add_session = [&rig] {
    mov::app::PairFetch gauge{rig.providers.refs(), rig.saved, rig.time,
                              rig.time};
    const auto plan = mov::app::all_stations_plan({.inputs = rig.pairs.inputs(),
                                                   .run = rig.coast,
                                                   .now = test_now()});
    gauge.ask(std::get<mov::app::PairQuestion>(plan->tasks.back().data));
    REQUIRE(rig.until([&gauge] { return gauge.arrival() != nullptr; }));
    const auto answer = mov::app::saved_answer(
        *gauge.arrival(), mov::core::StationText::make("Gauge").value(),
        mov::core::Location::make({.lat = 29.0, .lon = -88.0}).value());
    REQUIRE(answer != nullptr);
    rig.saved.replace(std::vector(100, answer));
  };
  add_session();
  const auto rename = [&rig, number = 0]() mutable {
    rig.projects.rename(rig.run, QStringLiteral("Run %1").arg(++number));
  };
  WARN("Another run renamed, before: " << ms_of(rename) << " ms");
  rig.open();
  WARN("... with the dialog open: " << ms_of(rename) << " ms");
  rig.all.start();
  QElapsedTimer passed;
  passed.start();
  const double longest = longest_turn_ms(
      rig, [&passed] { return passed.hasExpired(30'000); });
  CHECK(rig.all.running());
  WARN("Half a minute: " << rig.all.statusText().toStdString()
                         << "; the longest time between two looks was "
                         << longest << " ms");
  WARN("... renamed while it runs: " << ms_of(rename) << " ms");
  WARN("Cancel: " << ms_of([&rig] { rig.all.cancel(); }) << " ms");
  WARN("Another zone: " << ms_of([&rig] { rig.set_zone("America/Chicago"); })
                        << " ms");
  rig.all.close();
  WARN("... renamed, with the dialog closed: " << ms_of(rename) << " ms");
}

// Its gauges are of a file, so that all can be compared.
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
  const double longest =
      longest_turn_ms(rig, [&rig] { return not rig.all.running(); });
  INFO(rig.all.statusText().toStdString());
  CHECK(rig.all.finished());
  WARN("All of " << count << " in " << all.elapsed()
                 << " ms; the longest time between two looks was "
                 << longest << " ms");
}
