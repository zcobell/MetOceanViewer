// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <cstddef>
#include <expected>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "bench_core.hpp"
#include "scenario.hpp"

namespace {

using namespace mov::bench;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

std::expected<Command, std::string> parse(
    std::initializer_list<std::string_view> args) {
  const std::vector<std::string_view> v(args);
  return parse_command_line(v);
}

Options parse_options(std::initializer_list<std::string_view> args) {
  const auto command = parse(args);
  REQUIRE(command.has_value());
  REQUIRE(std::holds_alternative<Options>(*command));
  return std::get<Options>(*command);
}

std::string parse_error(std::initializer_list<std::string_view> args) {
  const auto command = parse(args);
  REQUIRE(not command.has_value());
  return command.error();
}

// The value of an optional the test requires.
template <typename T>
T required(std::optional<T> value) {
  REQUIRE(value.has_value());
  return *std::move(value);  // NOLINT(bugprone-unchecked-optional-access)
}

// A frame whose every stage takes `ms`, its interval `interval_ms`.
FrameRecord frame(double interval_ms, double ms) {
  FrameRecord record{.interval_ms = interval_ms,
                     .gpu_ms = std::nullopt,
                     .drawings = 1,
                     .lines = 5};
  for (const Field<double>& stage : stage_fields) {
    record.*(stage.member) = ms;
  }
  return record;
}

// The statistics of the field of that name.
template <class T, std::size_t N>
StageStats named(const std::array<Field<T>, N>& fields,
                 const std::array<StageStats, N>& stats,
                 std::string_view name) {
  const auto at = std::ranges::find(fields, name, &Field<T>::name);
  REQUIRE(at != fields.end());
  return stats.at(static_cast<std::size_t>(at - fields.begin()));
}

}  // namespace

TEST_CASE("Without options the first scenarios run, the chart and its lines",
          "[chart_bench][options]") {
  const Options options = parse_options({});
  CHECK(options == default_options());
  REQUIRE(options.scenarios.size() == default_scenarios);
  CHECK(options.scenarios.front() == d69_scenario);
  CHECK(options.parts == std::vector<Parts>{Parts::chart, Parts::lines});
  CHECK(options.frames == 600);
  CHECK(options.warmup_frames == 120);
  CHECK(options.runs == 3);
  CHECK(options.size == WindowSize{.width = 1280, .height = 720});
  CHECK(options.graphics_api == GraphicsApi::app);
  CHECK(not options.pointer_hz);
  CHECK(not options.cold_cache);
  CHECK(not options.samples);
  CHECK(not options.declared_device);
  CHECK(not options.gpu_timestamps);
  CHECK(not options.interactive);
}

TEST_CASE("parse_command_line reads every option", "[chart_bench][options]") {
  const Options options = parse_options({"--scenario",
                                         "tiny",
                                         "--scenario=d69",
                                         "--parts",
                                         "lines",
                                         "--parts=chart",
                                         "--frames",
                                         "10",
                                         "--warmup=0",
                                         "--runs",
                                         "2",
                                         "--size",
                                         "640x480",
                                         "--pointer",
                                         "1000",
                                         "--cold-cache",
                                         "--samples=1",
                                         "--graphics-api",
                                         "opengl",
                                         "--device-type",
                                         "integrated",
                                         "--gpu-timestamps",
                                         "--interactive"});
  CHECK(options.scenarios ==
        std::vector<Scenario>{scenarios.back(), d69_scenario});
  CHECK(options.parts == std::vector<Parts>{Parts::lines, Parts::chart});
  CHECK(options.frames == 10);
  CHECK(options.warmup_frames == 0);
  CHECK(options.runs == 2);
  CHECK(options.size == WindowSize{.width = 640, .height = 480});
  CHECK(options.pointer_hz == 1'000);
  CHECK(options.cold_cache);
  CHECK(options.samples == 1);
  CHECK(options.graphics_api == GraphicsApi::opengl);
  CHECK(options.declared_device == DeviceType::integrated);
  CHECK(options.gpu_timestamps);
  CHECK(options.interactive);
  CHECK(parse_options({"--device-type", "discrete"}).declared_device ==
        DeviceType::discrete);
}

TEST_CASE("A scenario is chosen by name, or all but the smoke test's",
          "[chart_bench][options]") {
  for (const Scenario& scenario : scenarios) {
    INFO(scenario.name);
    CHECK(parse_options({"--scenario", scenario.name}).scenarios ==
          std::vector<Scenario>{scenario});
    CHECK_THAT(usage(), ContainsSubstring(std::string{scenario.name}));
  }
  CHECK(parse_options({"--scenario", "all"}).scenarios ==
        std::vector<Scenario>(scenarios.begin(), scenarios.end() - 1));
}

TEST_CASE("parse_command_line reads the names to_string gives",
          "[chart_bench][options]") {
  for (const GraphicsApi api :
       {GraphicsApi::app, GraphicsApi::opengl, GraphicsApi::direct3d11,
        GraphicsApi::direct3d12, GraphicsApi::metal, GraphicsApi::vulkan}) {
    INFO(to_string(api));
    CHECK(parse_options({"--graphics-api", to_string(api)}).graphics_api ==
          api);
  }
  for (const Parts parts : {Parts::chart, Parts::lines, Parts::expanded}) {
    CHECK(parse_options({"--parts", to_string(parts)}).parts ==
          std::vector<Parts>{parts});
  }
}

TEST_CASE("parse_command_line asks for help", "[chart_bench][options]") {
  for (const std::string_view help : {"--help", "-h"}) {
    const auto command = parse({"--frames", "5", help, "--bogus"});
    REQUIRE(command.has_value());
    CHECK(std::holds_alternative<ShowHelp>(*command));
  }
}

TEST_CASE("parse_command_line names the argument at fault",
          "[chart_bench][options]") {
  CHECK_THAT(parse_error({"--bogus", "1"}), ContainsSubstring("--bogus"));
  CHECK_THAT(parse_error({"--frames"}), ContainsSubstring("missing"));
  CHECK_THAT(parse_error({"--frames", "0"}), ContainsSubstring("--frames"));
  CHECK_THAT(parse_error({"--frames", "ten"}), ContainsSubstring("ten"));
  CHECK_THAT(parse_error({"--warmup", "-1"}), ContainsSubstring("--warmup"));
  CHECK_THAT(parse_error({"--runs", "0"}), ContainsSubstring("--runs"));
  CHECK_THAT(parse_error({"--size", "100x100"}), ContainsSubstring("--size"));
  CHECK_THAT(parse_error({"--size", "800"}), ContainsSubstring("--size"));
  CHECK_THAT(parse_error({"--graphics-api", "glide"}),
             ContainsSubstring("glide"));
  CHECK_THAT(parse_error({"--graphics-api", "default"}),
             ContainsSubstring("app, opengl"));
  CHECK_THAT(parse_error({"--parts", "axes"}), ContainsSubstring("--parts"));
  CHECK_THAT(parse_error({"--pointer", "1001"}),
             ContainsSubstring("--pointer"));
  CHECK_THAT(parse_error({"--samples", "0"}), ContainsSubstring("--samples"));
  CHECK_THAT(parse_error({"--device-type", "cpu"}),
             ContainsSubstring("integrated, discrete"));
  CHECK_THAT(parse_error({"--scenario", "nine"}), ContainsSubstring("nine"));
}

TEST_CASE("percentile is the nearest rank", "[chart_bench][stats]") {
  std::vector<double> hundred;
  for (int i = 1; i <= 100; ++i) {
    hundred.push_back(i);
  }
  CHECK(percentile(hundred, 0.50) == 50.0);
  CHECK(percentile(hundred, 0.95) == 95.0);
  CHECK(percentile(hundred, 0.99) == 99.0);
  CHECK(percentile(hundred, 1.0) == 100.0);
  CHECK(percentile(hundred, 0.001) == 1.0);
  const std::vector<double> one{7.0};
  CHECK(percentile(one, 0.95) == 7.0);
  // 10 samples: the 95th percentile is the 10th, the 50th the 5th.
  const std::vector<double> ten{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  CHECK(percentile(ten, 0.95) == 10.0);
  CHECK(percentile(ten, 0.50) == 5.0);
}

TEST_CASE("summarize sorts and summarizes", "[chart_bench][stats]") {
  CHECK(not summarize({}).has_value());
  const auto s = summarize({4.0, 1.0, 3.0, 2.0});
  CHECK(s == Summary{.count = 4,
                     .mean = 2.5,
                     .p50 = 2.0,
                     .p95 = 4.0,
                     .p99 = 4.0,
                     .max = 4.0});
}

TEST_CASE("analyze attributes the slow frames to their stages",
          "[chart_bench][stats]") {
  CHECK(not analyze({}).has_value());
  // 18 frames of 16.7 ms whose stages take 1 ms, and two of 300 ms whose
  // stages take 50 ms: the slow frames' medians are those two's.
  std::vector<FrameRecord> frames(18, frame(16.7, 1.0));
  frames.push_back(frame(300.0, 50.0));
  frames.push_back(frame(300.0, 50.0));
  frames.back().gpu_ms = 4.0;
  const FrameAnalysis a = required(analyze(frames));
  CHECK(a.interval.count == 20);
  CHECK(a.interval.p50 == 16.7);
  CHECK(a.interval.p95 == 300.0);
  CHECK(a.interval.max == 300.0);
  for (const StageStats& stage : a.stages) {
    CHECK(stage == StageStats{.p50 = 1.0, .p95 = 50.0, .slow_p50 = 50.0});
  }
  CHECK(a.gpu == StageStats{.p50 = 4.0, .p95 = 4.0, .slow_p50 = 4.0});
  CHECK(named(count_fields, a.counts, "lines") ==
        StageStats{.p50 = 5.0, .p95 = 5.0, .slow_p50 = 5.0});
  CHECK(named(count_fields, a.counts, "drawings").p50 == 1.0);
  CHECK(a.disturbed_frames == 2);

  // With more slow frames, the slow median is theirs.
  std::vector<FrameRecord> half(10, frame(16.7, 1.0));
  for (int i = 0; i < 10; ++i) {
    half.push_back(frame(50.0, 30.0));
  }
  const FrameAnalysis b = required(analyze(half));
  CHECK(b.interval.p95 == 50.0);
  const StageStats present = named(stage_fields, b.stages, "present");
  CHECK(present.slow_p50 == 30.0);
  CHECK(present.p50 == 1.0);
  CHECK(not b.gpu.has_value());
  CHECK(b.disturbed_frames == 0);
}

TEST_CASE("One slow frame in twenty is above the p95, which all then reach",
          "[chart_bench][stats]") {
  std::vector<FrameRecord> frames(19, frame(16.7, 1.0));
  frames.push_back(frame(300.0, 50.0));
  const FrameAnalysis a = required(analyze(frames));
  CHECK(a.interval.p95 == 16.7);
  CHECK(a.stages.front() ==
        StageStats{.p50 = 1.0, .p95 = 1.0, .slow_p50 = 1.0});
}

TEST_CASE("The GPU's times count though no slow frame has one",
          "[chart_bench][stats]") {
  std::vector<FrameRecord> frames(18, frame(16.7, 1.0));
  frames.front().gpu_ms = 3.0;
  frames.push_back(frame(50.0, 30.0));
  frames.push_back(frame(50.0, 30.0));
  CHECK(required(analyze(frames)).gpu ==
        StageStats{.p50 = 3.0, .p95 = 3.0, .slow_p50 = std::nullopt});
}

TEST_CASE("infer_refresh_hz reads the period from vsync'd intervals",
          "[chart_bench][stats]") {
  CHECK(required(infer_refresh_hz(16.67, 60.0)) == Approx(60.0).margin(0.1));
  // Two periods per frame at 60 Hz still say 60 Hz.
  CHECK(required(infer_refresh_hz(33.33, 60.0)) == Approx(60.0).margin(0.1));
  // Intervals that are no whole number of periods: the screen's rate is not
  // what the frames keep (variable refresh, or a wrong report).
  CHECK(required(infer_refresh_hz(25.0, 60.0)) == Approx(80.0));
  CHECK(not infer_refresh_hz(0.0, 60.0).has_value());
  // 19 periods fit 59 Hz as well as 19.5 fit 60: nothing to infer.
  CHECK(not infer_refresh_hz(321.0, 60.0).has_value());
  CHECK(infer_refresh_hz(66.7, 60.0).has_value());
  CHECK(not infer_refresh_hz(16.7, 0.0).has_value());
}
