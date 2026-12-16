// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <cmath>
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
#include "m4.hpp"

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

constexpr TimeWindow year{.first_ms = year_start_ms,
                          .last_ms = year_start_ms + year_ms};

std::size_t samples(const Series& series) {
  std::size_t total = 0;
  for (const Run& run : series.runs) {
    total += run.time_ms.size();
  }
  return total;
}

// A frame whose every stage takes `ms`, its interval `interval_ms`.
FrameRecord frame(double interval_ms, double ms) {
  return FrameRecord{.interval_ms = interval_ms,
                     .gui_ms = ms,
                     .refill_ms = ms,
                     .ticks_ms = ms,
                     .frame_wait_ms = ms,
                     .render_cpu_ms = ms,
                     .present_ms = ms,
                     .gpu_ms = std::nullopt,
                     .lines_drawn = 5};
}

}  // namespace

TEST_CASE("parse_scenario reads <series>x<points>[:gaps]",
          "[chart_bench][options]") {
  CHECK(parse_scenario("5x525600") == d69_no_gap_scenario);
  CHECK(parse_scenario("5x525600:gaps") == d69_scenario);
  CHECK(parse_scenario("1x2") ==
        Scenario{.series = 1, .points = 2, .gaps = Gaps::none});
  for (const std::string_view bad :
       {"", "5", "5x", "x5", "0x10", "6x10", "5x1", "5X10", "-1x10", "5x10x3",
        "5x10000001", " 5x10", "5x10 ", "5x10:gap", "5x10:gaps:gaps",
        ":gaps"}) {
    INFO(bad);
    REQUIRE(not parse_scenario(bad).has_value());
    CHECK_THAT(parse_scenario(bad).error(), ContainsSubstring("--scenario"));
  }
}

TEST_CASE("parse_command_line defaults to D69's data sets and parts",
          "[chart_bench][options]") {
  const Options options = parse_options({});
  CHECK(options == default_options());
  CHECK(options.scenarios == std::vector<Scenario>{d69_scenario,
                                                   d69_no_gap_scenario,
                                                   prototype_scenario});
  CHECK(options.parts == std::vector<Parts>{Parts::all, Parts::lines});
  CHECK(options.frames == 600);
  CHECK(options.warmup_frames == 120);
  CHECK(options.runs == 3);
  CHECK(options.size == WindowSize{.width = 1280, .height = 720});
  CHECK(options.columns == Columns::device);
  CHECK(options.graphics_api == GraphicsApi::app);
  CHECK(not options.declared_device);
  CHECK(not options.gpu_timestamps);
  CHECK(not options.interactive);
}

TEST_CASE("parse_command_line reads every option", "[chart_bench][options]") {
  const Options options = parse_options({"--scenario",
                                         "2x100",
                                         "--scenario=1x50:gaps",
                                         "--parts",
                                         "overlays",
                                         "--parts=lines",
                                         "--frames",
                                         "10",
                                         "--warmup=0",
                                         "--runs",
                                         "2",
                                         "--size",
                                         "640x480",
                                         "--columns",
                                         "logical",
                                         "--graphics-api",
                                         "opengl",
                                         "--device-type",
                                         "integrated",
                                         "--gpu-timestamps",
                                         "--interactive"});
  CHECK(options.scenarios ==
        std::vector<Scenario>{
            {.series = 2, .points = 100, .gaps = Gaps::none},
            {.series = 1, .points = 50, .gaps = Gaps::outages}});
  CHECK(options.parts == std::vector<Parts>{Parts::overlays, Parts::lines});
  CHECK(options.frames == 10);
  CHECK(options.warmup_frames == 0);
  CHECK(options.runs == 2);
  CHECK(options.size == WindowSize{.width = 640, .height = 480});
  CHECK(options.columns == Columns::logical);
  CHECK(options.graphics_api == GraphicsApi::opengl);
  CHECK(options.declared_device == DeviceType::integrated);
  CHECK(options.gpu_timestamps);
  CHECK(options.interactive);
  CHECK(parse_options({"--device-type", "discrete"}).declared_device ==
        DeviceType::discrete);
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
  for (const Parts parts : {Parts::all, Parts::lines, Parts::overlays}) {
    CHECK(parse_options({"--parts", to_string(parts)}).parts ==
          std::vector<Parts>{parts});
  }
  for (const Columns columns : {Columns::device, Columns::logical}) {
    CHECK(parse_options({"--columns", to_string(columns)}).columns == columns);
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
  CHECK_THAT(parse_error({"--columns", "half"}),
             ContainsSubstring("device, logical"));
  CHECK_THAT(parse_error({"--device-type", "cpu"}),
             ContainsSubstring("integrated, discrete"));
  CHECK_THAT(parse_error({"--scenario", "9x10"}),
             ContainsSubstring("--scenario"));
}

TEST_CASE("make_series spans the year at an even step", "[chart_bench][data]") {
  const Series s = make_series(1, 1'000, Gaps::none);
  REQUIRE(s.runs.size() == 1);
  const Run& run = s.runs.front();
  REQUIRE(run.time_ms.size() == 1'000);
  REQUIRE(run.value.size() == 1'000);
  CHECK(run.time_ms.front() == year_start_ms);
  const double step = year_ms / 1'000.0;
  for (std::size_t i = 1; i < run.time_ms.size(); ++i) {
    CHECK(run.time_ms[i] - run.time_ms[i - 1] == Approx(step));
  }
}

TEST_CASE("make_series is the same on every platform", "[chart_bench][data]") {
  // Golden values from an independent MT19937 written from the standard's
  // algorithm (its 10000th output for the default seed is 4123659995) and
  // Python's math.sin. mt19937's output is fixed by the standard; std::sin
  // may differ in the last bits.
  const Series s = make_series(1, 10, Gaps::none);
  REQUIRE(s.runs.size() == 1);
  CHECK(s.runs[0].value[0] == Approx(0.1781764254).margin(1e-9));
  CHECK(s.runs[0].value[7] == Approx(-0.1212303127).margin(1e-9));
  CHECK(make_series(3, 5'000, Gaps::outages).runs.size() ==
        make_series(3, 5'000, Gaps::outages).runs.size());
}

TEST_CASE("make_series stays inside the chart's value axis",
          "[chart_bench][data]") {
  for (std::size_t k = 0; k < max_series; ++k) {
    for (const Run& run : make_series(k, 525'600, Gaps::none).runs) {
      INFO("series " << k);
      CHECK(std::ranges::all_of(run.value,
                                [](double v) { return std::isfinite(v); }));
      const auto [lowest, highest] = std::ranges::minmax(run.value);
      CHECK(lowest > -1.6);
      CHECK(highest < 1.8);
    }
  }
}

TEST_CASE("make_series has realistic outages", "[chart_bench][data]") {
  for (std::size_t k = 0; k < max_series; ++k) {
    INFO("series " << k);
    const Series gappy = make_series(k, 525'600, Gaps::outages);
    // About 200 outages a year, about 1 % of the samples.
    CHECK(gappy.runs.size() >= 100);
    CHECK(gappy.runs.size() <= 300);
    const double missing =
        1.0 - static_cast<double>(samples(gappy)) / 525'600.0;
    CHECK(missing > 0.005);
    CHECK(missing < 0.02);
    for (const Run& run : gappy.runs) {
      REQUIRE(not run.time_ms.empty());
      REQUIRE(run.time_ms.size() == run.value.size());
    }
  }
}

TEST_CASE("make_series keeps the values of the samples kept",
          "[chart_bench][data]") {
  const Series whole = make_series(2, 20'000, Gaps::none);
  const Series gappy = make_series(2, 20'000, Gaps::outages);
  REQUIRE(gappy.runs.size() > 1);
  const double step = year_ms / 20'000.0;
  for (const Run& run : gappy.runs) {
    for (std::size_t i = 0; i < run.time_ms.size(); ++i) {
      const auto index = static_cast<std::size_t>(
          std::lround((run.time_ms[i] - year_start_ms) / step));
      REQUIRE(whole.runs[0].value[index] == run.value[i]);
    }
  }
  // Consecutive runs are apart by a gap.
  for (std::size_t r = 1; r < gappy.runs.size(); ++r) {
    CHECK(gappy.runs[r].time_ms.front() - gappy.runs[r - 1].time_ms.back() >
          1.5 * step);
  }
}

TEST_CASE("make_series gives a small series no outage it cannot hold",
          "[chart_bench][data]") {
  const Series tiny = make_series(0, 2, Gaps::outages);
  CHECK(samples(tiny) <= 2);
  CHECK(make_series(0, 2, Gaps::none).runs.size() == 1);
}

TEST_CASE("camera_pose zooms from the year to three days and back",
          "[chart_bench][camera]") {
  const TimeWindow start = camera_pose(0.0, year);
  CHECK(start.first_ms == year.first_ms);
  CHECK(start.last_ms == year.last_ms);

  const TimeWindow deepest = camera_pose(0.5, year);
  CHECK(deepest.last_ms - deepest.first_ms == Approx(year_ms / 120.0));
  CHECK((deepest.first_ms + deepest.last_ms) / 2.0 ==
        Approx(year.first_ms + year_ms / 2.0));

  const TimeWindow end = camera_pose(1.0, year);
  CHECK(end.first_ms == Approx(year.first_ms));
  CHECK(end.last_ms == Approx(year.last_ms));

  CHECK(camera_pose(-1.0, year) == start);
  CHECK(camera_pose(2.0, year) == camera_pose(1.0, year));
}

TEST_CASE("camera_pose stays inside the data", "[chart_bench][camera]") {
  for (int i = 0; i <= 1'000; ++i) {
    const TimeWindow pose = camera_pose(i / 1'000.0, year);
    INFO(i);
    REQUIRE(pose.first_ms >= year.first_ms);
    REQUIRE(pose.last_ms <= year.last_ms);
    REQUIRE(pose.first_ms < pose.last_ms);
  }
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
  // 19 frames of 16.7 ms whose stages take 1 ms, and one of 300 ms whose
  // stages take 50 ms: the slow frames' medians are that frame's.
  std::vector<FrameRecord> frames(19, frame(16.7, 1.0));
  frames.push_back(frame(300.0, 50.0));
  frames.back().gpu_ms = 4.0;
  const FrameAnalysis a = required(analyze(frames));
  CHECK(a.interval.count == 20);
  CHECK(a.interval.p50 == 16.7);
  CHECK(a.interval.p95 == 16.7);
  CHECK(a.interval.max == 300.0);
  // The p95 interval is 16.7: every frame is at or above it.
  CHECK(a.refill == StageStats{.p50 = 1.0, .p95 = 1.0, .slow_p50 = 1.0});
  CHECK(a.gui == StageStats{.p50 = 1.0, .p95 = 1.0, .slow_p50 = 1.0});
  CHECK(a.gpu == StageStats{.p50 = 4.0, .p95 = 4.0, .slow_p50 = 4.0});
  CHECK(a.lines_drawn == StageStats{.p50 = 5.0, .p95 = 5.0, .slow_p50 = 5.0});
  CHECK(a.disturbed_frames == 1);

  // With more slow frames, the slow median is theirs.
  std::vector<FrameRecord> half(10, frame(16.7, 1.0));
  for (int i = 0; i < 10; ++i) {
    half.push_back(frame(50.0, 30.0));
  }
  const FrameAnalysis b = required(analyze(half));
  CHECK(b.interval.p95 == 50.0);
  CHECK(b.present.slow_p50 == 30.0);
  CHECK(b.present.p50 == 1.0);
  CHECK(not b.gpu.has_value());
  CHECK(b.disturbed_frames == 0);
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
