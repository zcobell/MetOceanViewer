// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// The parts of a plain gauge's fetch joined into its answer.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/gauge.hpp"
#include "mov/test/must.hpp"

namespace {

namespace core = mov::core;
namespace cg = mov::core::gauge;
using mov::fetch::gauge::join;
using mov::test::must;
using std::chrono::seconds;

core::Time at(int second) { return core::Time{seconds{second}}; }

core::TimeRange range(int from, int to) {
  return must(core::TimeRange::make(at(from), at(to)));
}

cg::SeriesKey key(std::string_view text) {
  return must(cg::SeriesKey::make(std::string{text}));
}

struct Row {
  core::Time time;
  double value;
};

Row row(int second, double value) {
  return {.time = at(second), .value = value};
}

cg::Answered level(std::initializer_list<Row> rows,
                   std::optional<cg::Zero> zero = std::nullopt,
                   core::LengthUnit unit = core::LengthUnit::meter) {
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  for (const Row& row : rows) {
    times.push_back(row.time);
    samples.push_back(core::finite_or_missing(row.value));
  }
  return {.series = must(core::TimeSeries::make(
              std::move(times), std::move(samples),
              core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                                      .label = "",
                                      .unit = core::Unit{unit}}))),
          .zero = std::move(zero),
          .mean_over = std::nullopt};
}

std::vector<double> values(const cg::Answered& answered) {
  std::vector<double> out;
  for (const core::Sample& sample : answered.series.samples()) {
    out.push_back(must(sample.value()));
  }
  return out;
}

}  // namespace

TEST_CASE("a gauge's parts are joined by series, in plan order",
          "[fetch][spec][gauge]") {
  const auto joined =
      must(join({{{key("a"), level({row(0, 1.0), row(10, 2.0)})},
                  {key("b"), level({row(0, 7.0)})}},
                 {{key("a"), level({row(10, 9.0), row(20, 3.0)})}}},
                range(0, 100), {}));
  REQUIRE(joined.value.size() == 2);
  // At 10 s the earlier part's value stays, and the other is told.
  CHECK(values(joined.value.at(key("a"))) == std::vector{1.0, 2.0, 3.0});
  CHECK(values(joined.value.at(key("b"))) == std::vector{7.0});
  CHECK(joined.warnings.size() == 1);
}

TEST_CASE("a gauge's rows outside the range are cut", "[fetch][spec][gauge]") {
  const auto whole = [] {
    return std::vector<cg::Answer>{
        {{key("a"), level({row(0, 1.0), row(10, 2.0), row(20, 3.0)})},
         {key("b"), level({row(0, 7.0)})}}};
  };
  const auto joined = must(join(whole(), range(5, 15), {}));
  REQUIRE(joined.value.size() == 1);
  CHECK(values(joined.value.at(key("a"))) == std::vector{2.0});
  const auto none = join(whole(), range(50, 60), {});
  REQUIRE_FALSE(none);
  CHECK(std::holds_alternative<mov::fetch::NoData>(none.error()));
  CHECK_FALSE(join({}, range(0, 1), {}));
}

TEST_CASE("the first zero that came is the series'", "[fetch][spec][gauge]") {
  const cg::Zero chart = cg::Zero::unknown(core::VerticalDatum::cd);
  const cg::Zero staff = cg::Zero::unknown(core::VerticalDatum::stnd);
  const auto joined = must(join({{{key("a"), level({row(0, 1.0)})}},
                                 {{key("a"), level({row(1, 1.0)}, chart)}},
                                 {{key("a"), level({row(2, 1.0)}, staff)}}},
                                range(0, 100), {}));
  CHECK(joined.value.at(key("a")).zero == chart);
}

TEST_CASE("a stopped join is cancelled", "[fetch][spec][gauge]") {
  const auto cancelled = join({{{key("a"), level({row(0, 1.0)})}}}, range(0, 9),
                              core::StopToken{[] { return true; }});
  REQUIRE_FALSE(cancelled);
  CHECK(std::holds_alternative<core::Cancelled>(cancelled.error()));
}
