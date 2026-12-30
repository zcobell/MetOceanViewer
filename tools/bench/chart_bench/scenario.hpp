// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What chart_bench draws: its scenarios, their synthetic series and the
// script that moves the chart's window. Without Qt.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"

namespace mov::bench {

/// Which samples are missing.
enum class Gaps : std::uint8_t {
  none,
  /// About 1 % of them, in some 200 bursts a year, as gauges do.
  outages,
  /// Half an hour of every six.
  six_hourly,
  /// Eight hours or more of every day, no two of the same length, so that
  /// each series has more gaps than it draws (K2's 256 lines).
  daily,
  /// Every second sample is Dry: a line ends at each.
  alternate,
};

/// What the series are.
enum class Content : std::uint8_t {
  /// A station's observations each.
  observed,
  /// A station's predictions each: dashed lines, where the dashes can be seen
  /// (view::dashes_show).
  predicted,
  /// The same values as a model run's each, in the scenario's line style.
  run,
  /// The observed and the predicted level of one gauge and their difference,
  /// in two panes: the Details card's.
  gauge,
};

/// A data set and what the window does over it.
struct Scenario {
  std::string_view name;
  /// For people: one line.
  std::string_view what;
  std::size_t series;
  std::chrono::minutes step;
  /// Per series.
  std::size_t samples;
  Gaps gaps = Gaps::none;
  Content content = Content::observed;
  /// Of a run's lines.
  view::LineStyle line = view::LineStyle::solid;
  /// One pane per station, not one for all.
  bool stacked = false;
  /// The window of a steady pan, nearly the whole span if that is shorter.
  /// nullopt for the tour (tour_window), which zooms too.
  std::optional<std::chrono::days> pan = std::nullopt;
  /// The chart's width in logical pixels; nullopt for the window's.
  std::optional<int> width = std::nullopt;

  friend constexpr bool operator==(const Scenario&, const Scenario&) = default;
};

/// D69's data set. Judged by judge_d69.
inline constexpr Scenario d69_scenario{
    .name = "d69",
    .what = "5 series of a year of minutes with outages; zooms and pans",
    .series = 5,
    .step = std::chrono::minutes{1},
    .samples = 525'600,
    .gaps = Gaps::outages};

/// Every scenario, in the order they run in. The first `default_scenarios` run
/// when none is asked for; the last is for the smoke test.
inline constexpr std::size_t default_scenarios = 8;
inline constexpr std::array scenarios{
    d69_scenario,
    Scenario{.name = "year",
             .what = "6 series of a year of minutes, all of it in the window",
             .series = 6,
             .step = std::chrono::minutes{1},
             .samples = 525'600,
             .pan = std::chrono::days{365}},
    Scenario{.name = "dense",
             .what = "57 days of it: 32 samples a column of 2560",
             .series = 6,
             .step = std::chrono::minutes{1},
             .samples = 525'600,
             .pan = std::chrono::days{57}},
    Scenario{.name = "many-lines",
             .what = "30 days of it, half an hour lost every six: 720 lines",
             .series = 6,
             .step = std::chrono::minutes{1},
             .samples = 525'600,
             .gaps = Gaps::six_hourly,
             .pan = std::chrono::days{30}},
    Scenario{.name = "predicted",
             .what = "6 series of a year of hourly predictions, drawn solid",
             .series = 6,
             .step = std::chrono::minutes{60},
             .samples = 8'760,
             .content = Content::predicted,
             .pan = std::chrono::days{365}},
    Scenario{.name = "dashes",
             .what = "60 days of it: about the longest window with dashes",
             .series = 6,
             .step = std::chrono::minutes{60},
             .samples = 8'760,
             .content = Content::predicted,
             .pan = std::chrono::days{60}},
    Scenario{.name = "compare",
             .what = "6 stations' year of 6-minute samples in one pane",
             .series = 6,
             .step = std::chrono::minutes{6},
             .samples = 87'600,
             .pan = std::chrono::days{365}},
    Scenario{.name = "card",
             .what = "the Details card: a gauge's 30 days of 6-minute samples",
             .series = 3,
             .step = std::chrono::minutes{6},
             .samples = 7'200,
             .content = Content::gauge,
             .pan = std::chrono::days{30},
             .width = 472},
    Scenario{.name = "d69-no-gaps",
             .what = "d69 without its outages",
             .series = 5,
             .step = std::chrono::minutes{1},
             .samples = 525'600},
    Scenario{.name = "outages",
             .what = "year with d69's outages",
             .series = 6,
             .step = std::chrono::minutes{1},
             .samples = 525'600,
             .gaps = Gaps::outages,
             .pan = std::chrono::days{365}},
    Scenario{.name = "alternate",
             .what = "year with every second sample dry",
             .series = 6,
             .step = std::chrono::minutes{1},
             .samples = 525'600,
             .gaps = Gaps::alternate,
             .pan = std::chrono::days{365}},
    Scenario{.name = "most-lines",
             .what = "year with a long gap a day: 1536 lines, the most",
             .series = 6,
             .step = std::chrono::minutes{1},
             .samples = 525'600,
             .gaps = Gaps::daily,
             .pan = std::chrono::days{365}},
    Scenario{.name = "five-days",
             .what = "5 days of a year of minutes",
             .series = 6,
             .step = std::chrono::minutes{1},
             .samples = 525'600,
             .pan = std::chrono::days{5}},
    Scenario{.name = "compare-stacked",
             .what = "compare with a pane per station (the card shows three)",
             .series = 6,
             .step = std::chrono::minutes{6},
             .samples = 87'600,
             .stacked = true,
             .pan = std::chrono::days{365}},
    Scenario{.name = "card-year",
             .what = "the Details card: a gauge's year of minutes",
             .series = 3,
             .step = std::chrono::minutes{1},
             .samples = 525'600,
             .content = Content::gauge,
             .pan = std::chrono::days{365},
             .width = 472},
    Scenario{.name = "long-dashes",
             .what = "32 days of it: about the longest window with long dashes",
             .series = 6,
             .step = std::chrono::minutes{60},
             .samples = 8'760,
             .content = Content::run,
             .line = view::LineStyle::long_dashes,
             .pan = std::chrono::days{32}},
    Scenario{.name = "dots",
             .what = "60 days of it: about the longest window with dots",
             .series = 6,
             .step = std::chrono::minutes{60},
             .samples = 8'760,
             .content = Content::run,
             .line = view::LineStyle::dotted,
             .pan = std::chrono::days{60}},
    Scenario{.name = "tiny",
             .what = "2 short series, an outage or two; for the smoke test",
             .series = 2,
             .step = std::chrono::minutes{6},
             .samples = 2'000,
             .gaps = Gaps::outages},
};

static_assert(std::ranges::none_of(scenarios,
                                   [](const Scenario& s) {
                                     return s.series < 1 or s.series > 6 or
                                            s.samples < 2 or
                                            (s.content == Content::gauge and
                                             s.series != 3);
                                   }),
              "at most a slot's color each; a gauge has three series");

[[nodiscard]] constexpr std::string_view to_string(Gaps gaps) {
  switch (gaps) {
    case Gaps::none:
      return "none";
    case Gaps::outages:
      return "outages";
    case Gaps::six_hourly:
      return "six-hourly";
    case Gaps::daily:
      return "daily";
    case Gaps::alternate:
      return "alternate";
  }
  std::unreachable();
}

/// Series `index` of a scenario, from 2025-01-01T00:00Z on. Tides, a
/// random-walk surge and noise from a fixed seed, so every platform draws the
/// same data. A prediction is the tides alone, a difference all but them. A
/// gap leaves the samples beside it as they are.
[[nodiscard]] view::ShownSeries make_series(const Scenario& scenario,
                                            std::size_t index);

/// A window as shares of the span: 0 <= begin, 0 < width, begin + width <= 1.
struct WindowShare {
  double begin;
  double width;
  friend constexpr bool operator==(const WindowShare&,
                                   const WindowShare&) = default;
};

/// The tour's window at `phase` (0 to 1, clamped): from the whole span down to
/// 1/120 of it (a year to three days) and back, its center swinging across.
[[nodiscard]] WindowShare tour_window(double phase);

/// Where something is that goes from 0 to `room` and back, again and again,
/// after a way of `gone`. Preconditions: gone >= 0, room > 0.
[[nodiscard]] constexpr double there_and_back(double gone, double room) {
  const double turns = gone / (2.0 * room);
  const double within =
      turns - static_cast<double>(static_cast<std::int64_t>(turns));
  return 2.0 * room * std::min(within, 1.0 - within);
}

/// A steady pan's window, `width` wide, after `frames` frames at 60 Hz: 0.4 %
/// of itself a frame, there and back again.
[[nodiscard]] WindowShare pan_window(double frames, double width);

/// The scenario's window `position` frames into a script of `length`. Past its
/// end the tour starts again, and a steady pan goes on.
[[nodiscard]] WindowShare window_at(const Scenario& scenario, double position,
                                    double length);

/// The crosshair's place at `phase` (0 to 1, clamped) as a fraction of the
/// plot: three sweeps across and back, so that the readout changes each frame.
[[nodiscard]] constexpr double hover_fraction(double phase) {
  const double t = std::clamp(phase, 0.0, 1.0);
  constexpr double sweeps = 3.0;
  return 0.05 + there_and_back(2.0 * 0.9 * sweeps * t, 0.9);
}

}  // namespace mov::bench
