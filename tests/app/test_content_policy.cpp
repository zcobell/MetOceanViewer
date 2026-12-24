// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// content_policy (mov/app/details_chart.hpp): its table, row by row, over
// contents built by hand.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/details_chart.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/quantity.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/viewport.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::app::ChartContent;
using mov::app::ChartParameter;
using mov::app::ChartState;
using mov::app::ChartSubject;
using mov::app::content_policy;
using mov::app::ContentPolicy;
using mov::app::LastChart;
using mov::app::Reset;
using mov::app::Restore;
using mov::test::chart::content_from;
using mov::test::chart::gauge_specs;
using mov::test::chart::station;
using mov::test::chart::t0;
using namespace std::chrono_literals;

core::QueryRange preset(view::RangePreset which) {
  return view::range_of(which);
}

/// The state Restore gives, or nullopt for another policy.
std::optional<ChartState> restored(const ContentPolicy& policy) {
  const auto* restore = std::get_if<Restore>(&policy);
  return restore != nullptr ? std::optional{restore->state} : std::nullopt;
}

bool resets(const ContentPolicy& policy) {
  return std::holds_alternative<Reset>(policy);
}

}  // namespace

TEST_CASE("content_policy: what each change keeps of the chart",
          "[app][details][chart]") {
  const view::StationRef gauge = station("8729840");
  const core::coops::ProductChoice level = core::coops::ObservedVsPredicted{};
  const ChartContent content = content_from(gauge_specs());
  REQUIRE(content.span().has_value());
  const ChartSubject subject{.station = gauge,
                             .parameter = level,
                             .range = preset(view::RangePreset::last_3_days)};
  const auto with = [&subject](auto change) {
    ChartSubject s = subject;
    change(s);
    return s;
  };
  // Observed hidden, the residual shown, zoomed in.
  const LastChart last{
      .subject = subject,
      .content = content,
      .state = {.viewport = view::Viewport::make(*content.span(), 6min)
                                .zoomed(t0 + 24h, 0.25),
                .visible = {false, true, true}}};

  SECTION("nothing shown since the panel opened: a new chart") {
    CHECK(resets(content_policy(std::nullopt, subject, content.series())));
  }
  SECTION("the same subject: as the user left it") {
    CHECK(restored(content_policy(last, subject, content.series())) ==
          last.state);
  }
  SECTION("another range: its whole span, the same series hidden") {
    for (const auto& range :
         {std::optional{preset(view::RangePreset::last_24_hours)},
          std::optional{
              core::QueryRange{core::Between{.range = *content.span()}}}}) {
      const auto state = restored(
          content_policy(last, with([&](ChartSubject& s) { s.range = range; }),
                         content.series()));
      REQUIRE(state.has_value());
      CHECK(state->viewport.at_full_span());
      CHECK(state->visible == last.state.visible);
    }
  }
  SECTION("another station: a new chart") {
    CHECK(resets(content_policy(
        last, with([](ChartSubject& s) { s.station = station("8771450"); }),
        content.series())));
  }
  SECTION("another parameter: a new chart") {
    for (const ChartParameter& other :
         {ChartParameter{core::coops::ProductChoice{core::coops::AirGap{}}},
          ChartParameter{core::QuantityId{core::Quantity::wave_height}},
          ChartParameter{}}) {
      CHECK(resets(content_policy(
          last, with([&](ChartSubject& s) { s.parameter = other; }),
          content.series())));
    }
  }
}

TEST_CASE("content_policy matches the series, not their places",
          "[app][details][chart]") {
  const ChartSubject subject{
      .station = station("8729840"), .parameter = {}, .range = std::nullopt};
  const auto specs = gauge_specs();
  const ChartContent all = content_from(specs);
  REQUIRE(all.span().has_value());
  const auto visible_after = [&](const ChartContent& before,
                                 std::vector<bool> visible,
                                 const ChartContent& next) {
    const auto state = restored(content_policy(
        LastChart{.subject = subject,
                  .content = before,
                  .state = {.viewport = view::Viewport::make(*all.span(), 6min),
                            .visible = std::move(visible)}},
        subject, next.series()));
    REQUIRE(state.has_value());
    return state->visible;
  };
  using Flags = std::vector<bool>;
  const ChartContent observed = content_from({specs[0]});
  const ChartContent predicted = content_from({specs[1]});

  // The observations stopped, and came back.
  CHECK(visible_after(all, {true, false, true}, predicted) == Flags{false});
  CHECK(visible_after(predicted, {false}, all) == Flags{true, false, false});
  // A hidden Observed does not hide the Predicted in its place.
  CHECK(visible_after(observed, {false}, predicted) == Flags{true});
  // Another quantity, or another label, is another series.
  auto gust = specs[0];
  gust.quantity = core::Quantity::wind_gust;
  gust.datum = std::nullopt;
  CHECK(visible_after(observed, {false}, content_from({gust})) == Flags{true});
  CHECK(visible_after(all, {true, true, true}, ChartContent{}).empty());
}

TEST_CASE("content_policy knows a series as Chart's Keep does",
          "[app][details][chart]") {
  // Two copies of one rule (chart.cpp's same_series is private): what
  // Restore is given here is what Keep would do.
  const ChartSubject subject{
      .station = station("8729840"), .parameter = {}, .range = std::nullopt};
  const auto specs = gauge_specs();
  auto relabeled = specs[1];
  relabeled.label = "Modelled";
  const ChartContent before = content_from(specs);
  for (const auto& next :
       {content_from(specs), content_from({specs[1]}),
        content_from({specs[2], specs[0]}), content_from({relabeled})}) {
    mov::test::ManualTime time{t0};
    mov::app::Chart chart{time, time};
    chart.set_content(before, Reset{});
    for (int i = 0; i < 3; ++i) {
      chart.setVisible(i, i == 2);
    }
    const auto state = chart.state();
    REQUIRE(state.has_value());
    const auto policy = content_policy(
        LastChart{.subject = subject, .content = before, .state = *state},
        subject, next.series());
    chart.set_content(next, mov::app::Keep{});
    const auto kept = chart.state();
    chart.set_content(before, Reset{});
    chart.set_content(next, policy);
    CHECK(chart.state() == kept);
  }
}
