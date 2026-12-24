// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The time a chart spans (mov/view/chart_span.hpp; docs/chart-design.md
// section 5.4, K8).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <utility>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/series_display.hpp"

// TimeRange has begin() and end(), so Catch2 mistakes it for a range of
// iterators (as in tests/fetch/catch_strings.hpp).
template <>
struct Catch::StringMaker<mov::core::TimeRange> {
  static std::string convert(const mov::core::TimeRange& range) {
    return "[" + std::to_string(range.begin().time_since_epoch().count()) +
           ", " + std::to_string(range.end().time_since_epoch().count()) +
           ") ms";
  }
};

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

namespace {

constexpr core::Time t0{
    std::chrono::sys_days{std::chrono::year{2026} / 10 / 1}};

core::TimeRange range(core::Time begin, core::Time end) {
  const auto made = core::TimeRange::make(begin, end);
  REQUIRE(made.has_value());
  return *made;
}

view::ShownSeries missing_at(core::TimeAxis times) {
  std::vector<core::Sample> samples(times.size());
  auto made = core::TimeSeries::make(std::move(times), std::move(samples),
                                     core::SeriesMeta{});
  REQUIRE(made.has_value());
  return view::ShownSeries::make(*std::move(made), view::SeriesRole::other, 0);
}

}  // namespace

TEST_CASE("chart_span joins the request with every sample, a Missing one too",
          "[view][chart]") {
  const std::vector shown{missing_at({t0, t0 + 1h}),
                          missing_at({t0 - 1h, t0 + 30min})};
  // The last sample is inside the half-open range.
  CHECK(view::chart_span(std::nullopt, shown) == range(t0 - 1h, t0 + 1h + 1ms));
  // A station that stopped reporting: the request reaches past it.
  CHECK(view::chart_span(range(t0, t0 + 24h), shown) ==
        range(t0 - 1h, t0 + 24h));
  CHECK(
      view::chart_span(range(t0, t0 + 24h), std::vector<view::ShownSeries>{}) ==
      range(t0, t0 + 24h));
}

TEST_CASE("chart_span has no span without a request or a sample",
          "[view][chart]") {
  CHECK_FALSE(view::chart_span(std::nullopt, std::vector{missing_at({})}));
  CHECK_FALSE(view::chart_span(std::nullopt, std::vector<view::ShownSeries>{}));
}

TEST_CASE("samples_span at Time's last instant", "[view][chart]") {
  const core::Time last = core::Time::max();
  const view::ShownSeries one = missing_at({last});
  CHECK_FALSE(view::samples_span(one.series()));
  const view::ShownSeries two = missing_at({last - 1ms, last});
  CHECK(view::samples_span(two.series()) == range(last - 1ms, last));
}
