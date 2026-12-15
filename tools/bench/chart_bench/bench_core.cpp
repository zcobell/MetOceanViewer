// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "bench_core.hpp"

#include <algorithm>
#include <array>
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

// ---- Command line
// ------------------------------------------------------------

namespace {

constexpr std::size_t max_points = 10'000'000;
constexpr std::size_t max_frames = 1'000'000;
constexpr std::size_t max_runs = 1'000;
constexpr std::size_t min_side = 200;
constexpr std::size_t max_side = 16'384;

struct NamedApi {
  std::string_view name;
  GraphicsApi api;
};
constexpr std::array named_apis{
    NamedApi{.name = "default", .api = GraphicsApi::platform_default},
    NamedApi{.name = "opengl", .api = GraphicsApi::opengl},
    NamedApi{.name = "d3d11", .api = GraphicsApi::direct3d11},
    NamedApi{.name = "d3d12", .api = GraphicsApi::direct3d12},
    NamedApi{.name = "metal", .api = GraphicsApi::metal},
    NamedApi{.name = "vulkan", .api = GraphicsApi::vulkan},
};

// A whole decimal number in [low, high].
std::optional<std::size_t> to_count(std::string_view text, std::size_t low,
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
std::optional<std::pair<std::size_t, std::size_t>> to_pair(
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

std::expected<WindowSize, std::string> parse_size(std::string_view text) {
  const auto pair = to_pair(text, min_side, max_side);
  if (not pair) {
    return std::unexpected{std::format(
        "--size: expected <width>x<height>, each {} to {}, got \"{}\"",
        min_side, max_side, text)};
  }
  return WindowSize{.width = static_cast<int>(pair->first),
                    .height = static_cast<int>(pair->second)};
}

std::expected<GraphicsApi, std::string> parse_api(std::string_view text) {
  const auto found = std::ranges::find(named_apis, text, &NamedApi::name);
  if (found == named_apis.end()) {
    return std::unexpected{std::format(
        "--graphics-api: expected default, opengl, d3d11, d3d12, metal or "
        "vulkan, got \"{}\"",
        text)};
  }
  return found->api;
}

std::expected<std::size_t, std::string> parse_count(std::string_view option,
                                                    std::string_view text,
                                                    std::size_t low,
                                                    std::size_t high) {
  const auto value = to_count(text, low, high);
  if (not value) {
    return std::unexpected{
        std::format("{}: expected a whole number from {} to {}, got \"{}\"",
                    option, low, high, text)};
  }
  return *value;
}

// Applies one option that takes a value.
std::expected<void, std::string> apply(std::string_view option,
                                       std::string_view value,
                                       bool& scenarios_given,
                                       Options& options) {
  const auto store = [](auto& field) {
    return [&field](auto parsed) { field = parsed; };
  };
  if (option == "--scenario") {
    if (not scenarios_given) {
      options.scenarios.clear();
      scenarios_given = true;
    }
    return parse_scenario(value).transform(
        [&](Scenario s) { options.scenarios.push_back(s); });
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
  if (option == "--graphics-api") {
    return parse_api(value).transform(store(options.graphics_api));
  }
  return std::unexpected{std::format("unknown option \"{}\"", option)};
}

}  // namespace

Options default_options() {
  return Options{.scenarios = {d69_scenario, prototype_scenario},
                 .frames = 600,
                 .warmup_frames = 120,
                 .runs = 3,
                 .size = {.width = 1280, .height = 720},
                 .graphics_api = GraphicsApi::platform_default,
                 .interactive = false};
}

std::expected<Scenario, std::string> parse_scenario(std::string_view text) {
  const auto pair = to_pair(text, 1, max_points);
  if (not pair or pair->first > max_series or pair->second < 2) {
    return std::unexpected{std::format(
        "--scenario: expected <series>x<points>, 1 to {} series of 2 to {} "
        "points, got \"{}\"",
        max_series, max_points, text)};
  }
  return Scenario{.series = pair->first, .points = pair->second};
}

std::expected<Command, std::string> parse_command_line(
    std::span<const std::string_view> args) {
  Options options = default_options();
  bool scenarios_given = false;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string_view arg = args[i];
    if (arg == "--help" or arg == "-h") {
      return ShowHelp{};
    }
    if (arg == "--interactive") {
      options.interactive = true;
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
    if (auto applied = apply(option, value, scenarios_given, options);
        not applied) {
      return std::unexpected{std::move(applied).error()};
    }
  }
  return options;
}

std::string_view usage() {
  return R"(Usage: chart_bench [options]

Qt Graphs fed with M4-decimated data, zoomed and panned by script (GH1, D69).
Prints one JSON line per run on stdout and a one-line summary per run on
stderr. See tools/bench/chart_bench/README.md.

  --scenario SxP       S series (1-5) of P points over one year; repeatable.
                       Default: --scenario 5x525600 --scenario 3x87600
  --frames N           measured frames per run (default 600)
  --warmup N           unmeasured frames before them (default 120)
  --runs N             runs per scenario (default 3)
  --size WxH           window size in logical pixels (default 1280x720)
  --graphics-api API   default, opengl, d3d11, d3d12, metal or vulkan
                       (default: Qt's choice for the platform)
  --interactive        show the first scenario for use by hand: wheel to
                       zoom, drag to pan; no measurement
  -h, --help           this text
)";
}

std::string_view to_string(GraphicsApi api) {
  const auto found = std::ranges::find(named_apis, api, &NamedApi::api);
  return found->name;
}

// ---- Data and the scripted camera
// --------------------------------------------

namespace {

// Uniform in [-1, 1) from mt19937, whose output the standard fixes (the
// standard's distributions are implementation-defined).
double uniform(std::mt19937& engine) {
  constexpr double scale = 0x1p-31;
  return static_cast<double>(engine()) * scale - 1.0;
}

}  // namespace

Series make_series(std::size_t index, std::size_t points) {
  constexpr double hour_ms = 3'600'000.0;
  constexpr double two_pi = 2.0 * std::numbers::pi;
  const double step_ms = year_ms / static_cast<double>(points);
  const auto k = static_cast<double>(index);
  std::mt19937 engine{42U + static_cast<std::uint32_t>(index)};
  Run all{.time_ms = std::vector<double>(points),
          .value = std::vector<double>(points)};
  double surge = 0.0;
  for (std::size_t i = 0; i < points; ++i) {
    const double hours = static_cast<double>(i) * step_ms / hour_ms;
    surge = 0.999 * surge + 0.006 * uniform(engine);
    const double tide = 0.45 * std::sin(two_pi * hours / 12.42 + 0.3 * k) +
                        0.18 * std::sin(two_pi * hours / 23.93) +
                        0.1 * std::sin(two_pi * hours / (24.0 * 14.77));
    all.time_ms[i] = year_start_ms + static_cast<double>(i) * step_ms;
    all.value[i] = tide + surge + 0.03 * uniform(engine) + 0.05 * k;
  }
  if (index != 0 or points < 1'000) {
    return Series{.runs = {std::move(all)}};
  }
  // An outage of 1/200 of the series a third of the way in.
  const std::size_t gap_begin = points / 3;
  const std::size_t gap_end = gap_begin + points / 200;
  const auto slice = [](const std::vector<double>& v, std::size_t from,
                        std::size_t to) {
    return std::vector<double>(v.begin() + static_cast<std::ptrdiff_t>(from),
                               v.begin() + static_cast<std::ptrdiff_t>(to));
  };
  return Series{.runs = {Run{.time_ms = slice(all.time_ms, 0, gap_begin),
                             .value = slice(all.value, 0, gap_begin)},
                         Run{.time_ms = slice(all.time_ms, gap_end, points),
                             .value = slice(all.value, gap_end, points)}}};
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

// ---- Statistics
// ----------------------------------------------------------------

double percentile(std::span<const double> sorted, double q) {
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

// ---- D69
// -------------------------------------------------------------------------

std::string_view to_string(DeviceType type) {
  switch (type) {
    case DeviceType::unknown:
      return "unknown";
    case DeviceType::integrated:
      return "integrated";
    case DeviceType::discrete:
      return "discrete";
    case DeviceType::external:
      return "external";
    case DeviceType::virtual_device:
      return "virtual";
    case DeviceType::cpu:
      return "cpu";
  }
  std::unreachable();
}

DeviceType classify_device(DeviceType reported, std::string_view device_name) {
  // Mesa llvmpipe and softpipe (OpenGL), lavapipe (Vulkan), SwiftShader,
  // and Windows' WARP ("Microsoft Basic Render Driver").
  constexpr std::array software{"llvmpipe", "softpipe", "lavapipe",
                                "swiftshader", "microsoft basic render"};
  std::string lower(device_name);
  std::ranges::transform(lower, lower.begin(), [](char c) {
    return c >= 'A' and c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  });
  const bool is_software = std::ranges::any_of(
      software, [&lower](std::string_view s) { return lower.contains(s); });
  return is_software ? DeviceType::cpu : reported;
}

std::string_view to_string(Verdict verdict) {
  switch (verdict) {
    case Verdict::pass:
      return "pass";
    case Verdict::fail:
      return "fail";
    case Verdict::not_applicable:
      return "not-applicable";
  }
  std::unreachable();
}

std::string_view d69_rule() {
  return "D69: on an integrated GPU, a 95th-percentile frame interval above "
         "about 33 ms (judged as > 36.7 ms, to allow for vsync steps) for 5 "
         "series x 525600 points swaps the line renderer (D67)";
}

Judgement judge_d69(Scenario scenario, DeviceType device,
                    double p95_interval_ms) {
  const bool exceeds = p95_interval_ms > d69_limit_ms;
  const auto judged = [exceeds](std::string_view reason) {
    return Judgement{.verdict = exceeds ? Verdict::fail : Verdict::pass,
                     .exceeds_limit = exceeds,
                     .reason = reason};
  };
  const auto not_judged = [exceeds](std::string_view reason) {
    return Judgement{.verdict = Verdict::not_applicable,
                     .exceeds_limit = exceeds,
                     .reason = reason};
  };
  if (scenario != d69_scenario) {
    return not_judged("D69 is judged on 5 series x 525600 points only");
  }
  switch (device) {
    case DeviceType::integrated:
      return judged("integrated GPU");
    case DeviceType::unknown:
      return judged(
          "the driver reports no device type: judged as integrated; confirm "
          "the GPU");
    case DeviceType::cpu:
      return not_judged(
          "software renderer: its numbers rank designs, they say nothing "
          "about a GPU");
    case DeviceType::discrete:
    case DeviceType::external:
    case DeviceType::virtual_device:
      return not_judged("D69's limit is for an integrated GPU");
  }
  std::unreachable();
}

}  // namespace mov::bench
