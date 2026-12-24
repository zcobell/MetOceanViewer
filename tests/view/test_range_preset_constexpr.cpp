// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The time-range presets (mov/view/range_preset.hpp).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"
#include "mov/view/range_preset.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;

}  // namespace

TEST_CASE("the presets are the latest 24 hours, 3, 5 and 30 days",
          "[view][presets]") {
  using std::chrono::hours;
  constexpr auto span_of = [](view::RangePreset p) {
    return view::info(p).span.duration();
  };
  STATIC_REQUIRE(span_of(view::RangePreset::last_24_hours) == hours{24});
  STATIC_REQUIRE(span_of(view::RangePreset::last_3_days) == hours{72});
  STATIC_REQUIRE(span_of(view::RangePreset::last_5_days) == hours{120});
  STATIC_REQUIRE(span_of(view::RangePreset::last_30_days) == hours{720});
  STATIC_REQUIRE(view::info(view::RangePreset::last_3_days).label ==
                 "Last 3 days");
  STATIC_REQUIRE(view::info(view::RangePreset::last_30_days).label ==
                 "Last 30 days");
  STATIC_REQUIRE(view::range_of(view::RangePreset::last_24_hours) ==
                 core::QueryRange{
                     core::Latest{.span = core::WindowSpan::of<24, hours>()}});
}

TEST_CASE("a query range is a preset only when it is one", "[view][presets]") {
  STATIC_REQUIRE(std::ranges::all_of(view::every_range_preset, [](auto p) {
    return view::preset_of(view::range_of(p)) == p;
  }));
  constexpr core::QueryRange six_hours{
      core::Latest{.span = core::WindowSpan::of<6, std::chrono::hours>()}};
  STATIC_REQUIRE(not view::preset_of(six_hours));
  constexpr core::Time t0{};
  constexpr core::QueryRange custom{core::Between{
      .range = *core::TimeRange::make(t0, t0 + std::chrono::hours{24})}};
  STATIC_REQUIRE(not view::preset_of(custom));
}
