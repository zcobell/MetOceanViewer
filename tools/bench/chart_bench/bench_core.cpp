// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "bench_core.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <expected>
#include <format>
#include <iterator>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "mov/core/to_vector.hpp"
#include "scenario.hpp"

namespace mov::bench {

// Command line

namespace {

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
    Named<Parts>{.name = "chart", .value = Parts::chart},
    Named<Parts>{.name = "lines", .value = Parts::lines},
    Named<Parts>{.name = "expanded", .value = Parts::expanded},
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

// The scenario of that name, or every one but the smoke test's.
[[nodiscard]] std::expected<std::span<const Scenario>, std::string>
parse_scenarios(std::string_view name) {
  const std::span<const Scenario> all{scenarios};
  if (name == "all") {
    return all.first(all.size() - 1);
  }
  const auto found = std::ranges::find(all, name, &Scenario::name);
  if (found == all.end()) {
    return std::unexpected{
        std::format("--scenario: no scenario \"{}\"; --help lists them", name)};
  }
  return std::span{found, 1};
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
    return parse_scenarios(value).transform([&](std::span<const Scenario> s) {
      if (not std::exchange(state.scenarios_given, true)) {
        options.scenarios.clear();
      }
      options.scenarios.insert(options.scenarios.end(), s.begin(), s.end());
    });
  }
  if (option == "--parts") {
    return parse_name(option, value, named_parts).transform([&](Parts p) {
      if (not std::exchange(state.parts_given, true)) {
        options.parts.clear();
      }
      options.parts.push_back(p);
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
  if (option == "--pointer") {
    return parse_count(option, value, 1, 1'000).transform([&](std::size_t hz) {
      options.pointer_hz = static_cast<int>(hz);
    });
  }
  if (option == "--samples") {
    return parse_count(option, value, 1, 16).transform([&](std::size_t n) {
      options.samples = static_cast<int>(n);
    });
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
  if (arg == "--cold-cache") {
    options.cold_cache = true;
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
      .scenarios = {scenarios.begin(), scenarios.begin() + default_scenarios},
      .parts = {Parts::chart, Parts::lines},
      .frames = gh1_plan.frames,
      .warmup_frames = gh1_plan.warmup_frames,
      .runs = gh1_plan.runs,
      .size = gh1_plan.size,
      .pointer_hz = std::nullopt,
      .cold_cache = false,
      .samples = std::nullopt,
      .graphics_api = GraphicsApi::app,
      .declared_device = std::nullopt,
      .gpu_timestamps = false,
      .interactive = false};
}

std::string usage() {
  std::string text = R"(Usage: chart_bench [options]

The application's chart, zoomed and panned by a script (GH1, D69). Prints one
JSON line per run and one per scenario and parts (their pooled summary and
D69's verdict) on stdout, and a line for each on stderr. See
tools/bench/chart_bench/README.md.

  --scenario NAME        one of the scenarios below, or all; repeatable.
                         Default: the ones marked *
  --parts P              chart (the Details panel's), lines (alone, as high as
                         the window) or expanded (the expanded chart, with
                         its overview); repeatable. Default: chart and lines
  --frames N             measured frames per run (default 600)
  --warmup N             unmeasured frames before them (default 120)
  --runs N               runs per scenario and parts (default 3)
  --size WxH             window size in logical pixels (default 1280x720)
  --pointer HZ           move by a pointer of 1 to 1000 Hz, not once a frame
  --cold-cache           empty the CPU's caches before each frame
  --samples N            samples a pixel of the lines (default: the app's)
  --graphics-api API     app (default: the app's, Metal on macOS and OpenGL
                         elsewhere), opengl, d3d11, d3d12, metal or vulkan
  --device-type T        integrated or discrete: what the GPU is, when the
                         driver does not say (OpenGL never does)
  --gpu-timestamps       also measure GPU time
  --interactive          show the first scenario for use by hand, as in the
                         application: drag, pinch, Ctrl (Cmd) with the wheel,
                         keys (--parts lines: drag and wheel only). Prints a
                         line for each second in which the lines were drawn
  -h, --help             this text

--pointer, --cold-cache, --samples and --gpu-timestamps change the time of a
frame: D69 is not judged with them.

Scenarios:
)";
  for (std::size_t i = 0; i < scenarios.size(); ++i) {
    text += std::format("{} {:<16} {}\n", i < default_scenarios ? '*' : ' ',
                        scenarios[i].name, scenarios[i].what);
  }
  return text;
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

// The statistics of the values of all frames, not empty, and of the slow ones.
[[nodiscard]] StageStats stats_of(std::vector<double> all,
                                  std::vector<double> slow) {
  std::ranges::sort(all);
  std::ranges::sort(slow);
  return {.p50 = percentile(all, 0.50),
          .p95 = percentile(all, 0.95),
          .slow_p50 = slow.empty() ? std::nullopt
                                   : std::optional{percentile(slow, 0.50)}};
}

// The statistics of each field. Precondition: there are frames.
template <typename T, std::size_t N>
[[nodiscard]] std::array<StageStats, N> stats_of_each(
    std::span<const FrameRecord> frames, std::span<const FrameRecord> slow,
    const std::array<Field<T>, N>& fields) {
  std::array<StageStats, N> out{};
  std::ranges::transform(fields, out.begin(), [&](const Field<T>& field) {
    const auto values = [&field](std::span<const FrameRecord> of) {
      return core::to_vector(
          of | std::views::transform([&field](const FrameRecord& frame) {
            return static_cast<double>(frame.*(field.member));
          }));
    };
    return stats_of(values(frames), values(slow));
  });
  return out;
}

// The GPU's times that there are.
[[nodiscard]] std::vector<double> gpu_times(
    std::span<const FrameRecord> frames) {
  std::vector<double> out;
  for (const FrameRecord& frame : frames) {
    if (frame.gpu_ms) {
      out.push_back(*frame.gpu_ms);
    }
  }
  return out;
}

}  // namespace

std::optional<FrameAnalysis> analyze(std::span<const FrameRecord> frames) {
  const auto interval = summarize(core::to_vector(
      frames | std::views::transform(&FrameRecord::interval_ms)));
  if (not interval) {
    return std::nullopt;
  }
  // At or above the p95 interval: one frame at least.
  std::vector<FrameRecord> slow;
  std::ranges::copy_if(frames, std::back_inserter(slow),
                       [at_least = interval->p95](const FrameRecord& frame) {
                         return frame.interval_ms >= at_least;
                       });
  std::vector<double> gpu = gpu_times(frames);
  return FrameAnalysis{
      .interval = *interval,
      .stages = stats_of_each(frames, slow, stage_fields),
      .counts = stats_of_each(frames, slow, count_fields),
      .gpu = gpu.empty()
                 ? std::nullopt
                 : std::optional{stats_of(std::move(gpu), gpu_times(slow))},
      .disturbed_frames = static_cast<std::size_t>(
          std::ranges::count_if(frames, [](const FrameRecord& frame) {
            return frame.interval_ms > disturbed_interval_ms;
          }))};
}

}  // namespace mov::bench
