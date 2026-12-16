// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "bench_core.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <numbers>
#include <numeric>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace mov::bench {

// Command line

namespace {

constexpr std::size_t max_points = 10'000'000;
constexpr std::size_t max_frames = 1'000'000;
constexpr std::size_t max_runs = 1'000;
constexpr std::size_t min_side = 200;
constexpr std::size_t max_side = 16'384;

template <typename T>
struct Named {
  std::string_view name;
  T value;
};

constexpr std::array named_apis{
    Named<GraphicsApi>{.name = "app", .value = GraphicsApi::app},
    Named<GraphicsApi>{.name = "opengl", .value = GraphicsApi::opengl},
    Named<GraphicsApi>{.name = "d3d11", .value = GraphicsApi::direct3d11},
    Named<GraphicsApi>{.name = "d3d12", .value = GraphicsApi::direct3d12},
    Named<GraphicsApi>{.name = "metal", .value = GraphicsApi::metal},
    Named<GraphicsApi>{.name = "vulkan", .value = GraphicsApi::vulkan},
};
constexpr std::array named_parts{
    Named<Parts>{.name = "all", .value = Parts::all},
    Named<Parts>{.name = "lines", .value = Parts::lines},
    Named<Parts>{.name = "overlays", .value = Parts::overlays},
};
constexpr std::array named_columns{
    Named<Columns>{.name = "device", .value = Columns::device},
    Named<Columns>{.name = "logical", .value = Columns::logical},
};
constexpr std::array named_device_types{
    Named<DeviceType>{.name = "integrated", .value = DeviceType::integrated},
    Named<DeviceType>{.name = "discrete", .value = DeviceType::discrete},
};

// The value named `text` in `names`, or an error listing the names.
template <typename T, std::size_t N>
[[nodiscard]] std::expected<T, std::string> parse_name(
    std::string_view option, std::string_view text,
    const std::array<Named<T>, N>& names) {
  const auto found = std::ranges::find(names, text, &Named<T>::name);
  if (found != names.end()) {
    return found->value;
  }
  std::string expected;
  for (const Named<T>& named : names) {
    expected += expected.empty() ? "" : ", ";
    expected += named.name;
  }
  return std::unexpected{std::format("{}: expected one of {}, got \"{}\"",
                                     option, expected, text)};
}

// A whole decimal number in [low, high].
[[nodiscard]] std::optional<std::size_t> to_count(std::string_view text,
                                                  std::size_t low,
                                                  std::size_t high) {
  std::size_t value = 0;
  const char* const first = text.data();
  const char* const end = first + text.size();
  const auto [stop, error] = std::from_chars(first, end, value);
  if (error != std::errc{} or stop != end or value < low or value > high) {
    return std::nullopt;
  }
  return value;
}

// "<a>x<b>" as two numbers, each in [low, high].
[[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> to_pair(
    std::string_view text, std::size_t low, std::size_t high) {
  const std::size_t x = text.find('x');
  if (x == std::string_view::npos) {
    return std::nullopt;
  }
  const auto a = to_count(text.substr(0, x), low, high);
  const auto b = to_count(text.substr(x + 1), low, high);
  if (not a or not b) {
    return std::nullopt;
  }
  return std::pair{*a, *b};
}

[[nodiscard]] std::expected<WindowSize, std::string> parse_size(
    std::string_view text) {
  const auto pair = to_pair(text, min_side, max_side);
  if (not pair) {
    return std::unexpected{std::format(
        "--size: expected <width>x<height>, each {} to {}, got \"{}\"",
        min_side, max_side, text)};
  }
  return WindowSize{.width = static_cast<int>(pair->first),
                    .height = static_cast<int>(pair->second)};
}

[[nodiscard]] std::expected<std::size_t, std::string> parse_count(
    std::string_view option, std::string_view text, std::size_t low,
    std::size_t high) {
  const auto value = to_count(text, low, high);
  if (not value) {
    return std::unexpected{
        std::format("{}: expected a whole number from {} to {}, got \"{}\"",
                    option, low, high, text)};
  }
  return *value;
}

// The command line read so far. A repeatable option's first use replaces
// its default.
struct ParseState {
  Options options = default_options();
  bool scenarios_given = false;
  bool parts_given = false;
};

template <typename T>
void append_first_replaces(std::vector<T>& values, bool& given, T value) {
  if (not given) {
    values.clear();
    given = true;
  }
  values.push_back(value);
}

// Applies one option that takes a value.
[[nodiscard]] std::expected<void, std::string> apply(ParseState& state,
                                                     std::string_view option,
                                                     std::string_view value) {
  Options& options = state.options;
  const auto store = [](auto& field) {
    return [&field](auto parsed) { field = parsed; };
  };
  if (option == "--scenario") {
    return parse_scenario(value).transform([&](Scenario s) {
      append_first_replaces(options.scenarios, state.scenarios_given, s);
    });
  }
  if (option == "--parts") {
    return parse_name(option, value, named_parts).transform([&](Parts p) {
      append_first_replaces(options.parts, state.parts_given, p);
    });
  }
  if (option == "--frames") {
    return parse_count(option, value, 1, max_frames)
        .transform(store(options.frames));
  }
  if (option == "--warmup") {
    return parse_count(option, value, 0, max_frames)
        .transform(store(options.warmup_frames));
  }
  if (option == "--runs") {
    return parse_count(option, value, 1, max_runs)
        .transform(store(options.runs));
  }
  if (option == "--size") {
    return parse_size(value).transform(store(options.size));
  }
  if (option == "--columns") {
    return parse_name(option, value, named_columns)
        .transform(store(options.columns));
  }
  if (option == "--graphics-api") {
    return parse_name(option, value, named_apis)
        .transform(store(options.graphics_api));
  }
  if (option == "--device-type") {
    return parse_name(option, value, named_device_types)
        .transform([&](DeviceType t) { options.declared_device = t; });
  }
  return std::unexpected{std::format("unknown option \"{}\"", option)};
}

// Applies a flag; false if `arg` is not one.
[[nodiscard]] bool apply_flag(Options& options, std::string_view arg) {
  if (arg == "--interactive") {
    options.interactive = true;
    return true;
  }
  if (arg == "--gpu-timestamps") {
    options.gpu_timestamps = true;
    return true;
  }
  return false;
}

}  // namespace

Options default_options() {
  return Options{
      .scenarios = {d69_scenario, d69_no_gap_scenario, prototype_scenario},
      .parts = {Parts::all, Parts::lines},
      .frames = 600,
      .warmup_frames = 120,
      .runs = 3,
      .size = {.width = 1280, .height = 720},
      .columns = Columns::device,
      .graphics_api = GraphicsApi::app,
      .declared_device = std::nullopt,
      .gpu_timestamps = false,
      .interactive = false};
}

std::expected<Scenario, std::string> parse_scenario(std::string_view text) {
  constexpr std::string_view gaps_suffix = ":gaps";
  const bool gaps = text.ends_with(gaps_suffix);
  const auto pair =
      to_pair(gaps ? text.substr(0, text.size() - gaps_suffix.size()) : text, 1,
              max_points);
  if (not pair or pair->first > max_series or pair->second < 2) {
    return std::unexpected{std::format(
        "--scenario: expected <series>x<points>[:gaps], 1 to {} series of 2 "
        "to {} points, got \"{}\"",
        max_series, max_points, text)};
  }
  return Scenario{.series = pair->first,
                  .points = pair->second,
                  .gaps = gaps ? Gaps::outages : Gaps::none};
}

std::expected<Command, std::string> parse_command_line(
    std::span<const std::string_view> args) {
  ParseState state;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string_view arg = args[i];
    if (arg == "--help" or arg == "-h") {
      return ShowHelp{};
    }
    if (apply_flag(state.options, arg)) {
      continue;
    }
    // --option=value or --option value
    const std::size_t equals = arg.find('=');
    const std::string_view option = arg.substr(0, equals);
    std::string_view value;
    if (equals != std::string_view::npos) {
      value = arg.substr(equals + 1);
    } else if (i + 1 < args.size()) {
      value = args[++i];
    } else {
      return std::unexpected{std::format("{}: missing its value", arg)};
    }
    if (auto applied = apply(state, option, value); not applied) {
      return std::unexpected{std::move(applied).error()};
    }
  }
  return std::move(state.options);
}

// Data and the scripted camera

namespace {

// Uniform in [-1, 1) from mt19937, whose output the standard fixes (the
// standard's distributions are implementation-defined).
[[nodiscard]] double uniform(std::mt19937& engine) {
  constexpr double scale = 0x1p-31;
  return static_cast<double>(engine()) * scale - 1.0;
}

// Where samples are missing: bursts starting at random, about one per
// `period` samples, each 1 to 2 × mean_length samples long, from their own
// engine so the values do not depend on them. Some 200 outages and 1 % of
// the samples over a year at 1-minute data.
class Outages {
 public:
  Outages(std::size_t index, std::size_t points)
      : engine_{1'000U + static_cast<std::uint32_t>(index)},
        period_{std::max<std::size_t>(1, points / outages_per_year(points))},
        mean_length_{std::max<std::size_t>(
            1, points / 100 / outages_per_year(points))} {}

  // Whether sample i (asked in order) is missing.
  [[nodiscard]] bool missing(std::size_t i) {
    if (i < end_) {
      return true;
    }
    if (engine_() % period_ == 0) {
      end_ = i + 1 + engine_() % (2 * mean_length_);
      return true;
    }
    return false;
  }

 private:
  [[nodiscard]] static std::size_t outages_per_year(std::size_t points) {
    return std::max<std::size_t>(1, points / 2'628);
  }

  std::mt19937 engine_;
  std::size_t period_;
  std::size_t mean_length_;
  std::size_t end_ = 0;
};

}  // namespace

Series make_series(std::size_t index, std::size_t points, Gaps gaps) {
  constexpr double hour_ms = 3'600'000.0;
  constexpr double two_pi = 2.0 * std::numbers::pi;
  const double step_ms = year_ms / static_cast<double>(points);
  const auto k = static_cast<double>(index);
  std::mt19937 engine{42U + static_cast<std::uint32_t>(index)};
  Outages outages{index, points};
  Series series;
  bool in_gap = true;  // the first sample kept starts a run
  double surge = 0.0;
  for (std::size_t i = 0; i < points; ++i) {
    const double hours = static_cast<double>(i) * step_ms / hour_ms;
    surge = 0.999 * surge + 0.006 * uniform(engine);
    const double tide = 0.45 * std::sin(two_pi * hours / 12.42 + 0.3 * k) +
                        0.18 * std::sin(two_pi * hours / 23.93) +
                        0.1 * std::sin(two_pi * hours / (24.0 * 14.77));
    const double value = tide + surge + 0.03 * uniform(engine) + 0.05 * k;
    if (gaps == Gaps::outages and outages.missing(i)) {
      in_gap = true;
      continue;
    }
    if (in_gap) {
      series.runs.emplace_back();
      if (gaps == Gaps::none) {
        series.runs.back().time_ms.reserve(points);
        series.runs.back().value.reserve(points);
      }
      in_gap = false;
    }
    series.runs.back().time_ms.push_back(year_start_ms +
                                         static_cast<double>(i) * step_ms);
    series.runs.back().value.push_back(value);
  }
  return series;
}

TimeWindow camera_pose(double phase, TimeWindow full) {
  constexpr double deepest_zoom = 120.0;
  const double t = std::clamp(phase, 0.0, 1.0);
  const double extent = full.last_ms - full.first_ms;
  const double span = extent * std::exp(-std::log(deepest_zoom) *
                                        std::sin(std::numbers::pi * t));
  const double center = full.first_ms + extent / 2.0 +
                        0.3 * extent * std::sin(2.0 * std::numbers::pi * t);
  // span <= extent, so the clamp's bounds are ordered.
  const double first = std::clamp(center - span / 2.0, full.first_ms,
                                  std::max(full.first_ms, full.last_ms - span));
  return TimeWindow{.first_ms = first,
                    .last_ms = std::min(first + span, full.last_ms)};
}

// Statistics

double percentile(std::span<const double> sorted, double q) {
  assert(not sorted.empty() and q > 0.0 and q <= 1.0);
  const double rank = std::ceil(q * static_cast<double>(sorted.size()));
  const auto index = static_cast<std::size_t>(std::max(rank, 1.0)) - 1;
  return sorted[std::min(index, sorted.size() - 1)];
}

std::optional<Summary> summarize(std::vector<double> samples) {
  if (samples.empty()) {
    return std::nullopt;
  }
  std::ranges::sort(samples);
  const double total = std::accumulate(samples.begin(), samples.end(), 0.0);
  return Summary{.count = samples.size(),
                 .mean = total / static_cast<double>(samples.size()),
                 .p50 = percentile(samples, 0.50),
                 .p95 = percentile(samples, 0.95),
                 .p99 = percentile(samples, 0.99),
                 .max = samples.back()};
}

namespace {

// A stage's statistics; `value` gives a frame's (nullopt: not measured).
// nullopt if no frame has one.
template <typename Value>
[[nodiscard]] std::optional<StageStats> stage(
    std::span<const FrameRecord> frames, double slow_interval_ms, Value value) {
  std::vector<double> all;
  std::vector<double> slow;
  all.reserve(frames.size());
  for (const FrameRecord& frame : frames) {
    if (const std::optional<double> v = value(frame)) {
      all.push_back(*v);
      if (frame.interval_ms >= slow_interval_ms) {
        slow.push_back(*v);
      }
    }
  }
  if (all.empty() or slow.empty()) {
    return std::nullopt;
  }
  std::ranges::sort(all);
  std::ranges::sort(slow);
  return StageStats{.p50 = percentile(all, 0.50),
                    .p95 = percentile(all, 0.95),
                    .slow_p50 = percentile(slow, 0.50)};
}

// A stage every frame has.
template <typename Value>
[[nodiscard]] StageStats always(std::span<const FrameRecord> frames,
                                double slow_interval_ms, Value value) {
  return stage(frames, slow_interval_ms,
               [&value](const FrameRecord& frame) -> std::optional<double> {
                 return value(frame);
               })
      .value_or(StageStats{.p50 = 0.0, .p95 = 0.0, .slow_p50 = 0.0});
}

}  // namespace

std::optional<FrameAnalysis> analyze(std::span<const FrameRecord> frames) {
  std::vector<double> intervals;
  intervals.reserve(frames.size());
  for (const FrameRecord& frame : frames) {
    intervals.push_back(frame.interval_ms);
  }
  const auto interval = summarize(std::move(intervals));
  if (not interval) {
    return std::nullopt;
  }
  // The slow frames: at or above the p95 interval, at least one frame.
  const double slow = interval->p95;
  return FrameAnalysis{
      .interval = *interval,
      .gui = stage(frames, slow, [](const FrameRecord& f) { return f.gui_ms; }),
      .refill = always(frames, slow,
                       [](const FrameRecord& f) { return f.refill_ms; }),
      .ticks =
          always(frames, slow, [](const FrameRecord& f) { return f.ticks_ms; }),
      .frame_wait = always(
          frames, slow, [](const FrameRecord& f) { return f.frame_wait_ms; }),
      .render_cpu = always(
          frames, slow, [](const FrameRecord& f) { return f.render_cpu_ms; }),
      .present = always(frames, slow,
                        [](const FrameRecord& f) { return f.present_ms; }),
      .gpu = stage(frames, slow, [](const FrameRecord& f) { return f.gpu_ms; }),
      .lines_drawn = always(frames, slow,
                            [](const FrameRecord& f) {
                              return static_cast<double>(f.lines_drawn);
                            }),
      .disturbed_frames = static_cast<std::size_t>(
          std::ranges::count_if(frames, [](const FrameRecord& f) {
            return f.interval_ms > disturbed_interval_ms;
          }))};
}

}  // namespace mov::bench
