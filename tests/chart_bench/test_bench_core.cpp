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
#include <string>
#include <string_view>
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

constexpr TimeWindow year{.first_ms = year_start_ms,
                          .last_ms = year_start_ms + year_ms};

}  // namespace

TEST_CASE("parse_scenario reads <series>x<points>", "[chart_bench][options]") {
  CHECK(parse_scenario("5x525600") == Scenario{.series = 5, .points = 525'600});
  CHECK(parse_scenario("1x2") == Scenario{.series = 1, .points = 2});
  for (const std::string_view bad :
       {"", "5", "5x", "x5", "0x10", "6x10", "5x1", "5X10", "-1x10", "5x10x3",
        "5x10000001", " 5x10", "5x10 "}) {
    INFO(bad);
    REQUIRE(not parse_scenario(bad).has_value());
    CHECK_THAT(parse_scenario(bad).error(), ContainsSubstring("--scenario"));
  }
}

TEST_CASE("parse_command_line defaults to both D69 data sets",
          "[chart_bench][options]") {
  const Options options = parse_options({});
  CHECK(options == default_options());
  CHECK(options.scenarios ==
        std::vector<Scenario>{d69_scenario, prototype_scenario});
  CHECK(d69_scenario == Scenario{.series = 5, .points = 525'600});
  CHECK(options.frames == 600);
  CHECK(options.warmup_frames == 120);
  CHECK(options.runs == 3);
  CHECK(options.size == WindowSize{.width = 1280, .height = 720});
  CHECK(options.graphics_api == GraphicsApi::platform_default);
  CHECK(not options.interactive);
}

TEST_CASE("parse_command_line reads every option", "[chart_bench][options]") {
  const Options options =
      parse_options({"--scenario", "2x100", "--scenario=1x50", "--frames", "10",
                     "--warmup=0", "--runs", "2", "--size", "640x480",
                     "--graphics-api", "opengl", "--interactive"});
  CHECK(options.scenarios ==
        std::vector<Scenario>{{.series = 2, .points = 100},
                              {.series = 1, .points = 50}});
  CHECK(options.frames == 10);
  CHECK(options.warmup_frames == 0);
  CHECK(options.runs == 2);
  CHECK(options.size == WindowSize{.width = 640, .height = 480});
  CHECK(options.graphics_api == GraphicsApi::opengl);
  CHECK(options.interactive);
}

TEST_CASE("parse_command_line names every graphics API",
          "[chart_bench][options]") {
  for (const GraphicsApi api :
       {GraphicsApi::platform_default, GraphicsApi::opengl,
        GraphicsApi::direct3d11, GraphicsApi::direct3d12, GraphicsApi::metal,
        GraphicsApi::vulkan}) {
    const std::string_view name = to_string(api);
    INFO(name);
    CHECK(parse_options({"--graphics-api", name}).graphics_api == api);
  }
}

TEST_CASE("parse_command_line asks for help", "[chart_bench][options]") {
  for (const std::string_view help : {"--help", "-h"}) {
    const auto command = parse({"--frames", "5", help, "--bogus"});
    REQUIRE(command.has_value());
    CHECK(std::holds_alternative<ShowHelp>(*command));
  }
  CHECK_THAT(std::string{usage()}, ContainsSubstring("--scenario"));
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
  CHECK_THAT(parse_error({"--scenario", "9x10"}),
             ContainsSubstring("--scenario"));
}

TEST_CASE("make_series spans the year at an even step", "[chart_bench][data]") {
  const Series s = make_series(1, 1'000);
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
  const Series s = make_series(1, 10);
  REQUIRE(s.runs.size() == 1);
  CHECK(s.runs[0].value[0] == Approx(0.1781764254).margin(1e-9));
  CHECK(s.runs[0].value[7] == Approx(-0.1212303127).margin(1e-9));
  CHECK(make_series(3, 5'000).runs[0].value ==
        make_series(3, 5'000).runs[0].value);
}

TEST_CASE("make_series stays inside the chart's value axis",
          "[chart_bench][data]") {
  for (std::size_t k = 0; k < max_series; ++k) {
    for (const Run& run : make_series(k, 525'600).runs) {
      INFO("series " << k);
      CHECK(std::ranges::all_of(run.value,
                                [](double v) { return std::isfinite(v); }));
      const auto [lowest, highest] = std::ranges::minmax(run.value);
      CHECK(lowest > -1.6);
      CHECK(highest < 1.8);
    }
  }
}

TEST_CASE("make_series gives series 0 an outage", "[chart_bench][data]") {
  const Series s = make_series(0, 2'000);
  REQUIRE(s.runs.size() == 2);
  // 2000 / 3 = 666 before the gap, 2000 / 200 = 10 missing.
  CHECK(s.runs[0].time_ms.size() == 666);
  CHECK(s.runs[1].time_ms.size() == 2'000 - 666 - 10);
  CHECK(s.runs[1].time_ms.front() - s.runs[0].time_ms.back() ==
        Approx(11.0 * year_ms / 2'000.0));
  CHECK(make_series(0, 999).runs.size() == 1);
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

TEST_CASE("classify_device spots software renderers", "[chart_bench][d69]") {
  CHECK(classify_device(DeviceType::unknown,
                        "llvmpipe (LLVM 17.0.6, 256 bits)") == DeviceType::cpu);
  CHECK(classify_device(DeviceType::unknown, "Microsoft Basic Render Driver") ==
        DeviceType::cpu);
  CHECK(classify_device(DeviceType::integrated, "SwiftShader Device") ==
        DeviceType::cpu);
  CHECK(classify_device(DeviceType::unknown, "LLVMPIPE") == DeviceType::cpu);
  CHECK(classify_device(DeviceType::integrated, "Apple M2") ==
        DeviceType::integrated);
  CHECK(classify_device(DeviceType::unknown,
                        "Mesa Intel(R) UHD Graphics 620 (KBL GT2)") ==
        DeviceType::unknown);
}

TEST_CASE("judge_d69 applies the rule on an integrated GPU only",
          "[chart_bench][d69]") {
  CHECK(judge_d69(d69_scenario, DeviceType::integrated, 20.0) ==
        Judgement{.verdict = Verdict::pass,
                  .exceeds_limit = false,
                  .reason = "integrated GPU"});
  CHECK(judge_d69(d69_scenario, DeviceType::integrated, 33.3).verdict ==
        Verdict::pass);
  CHECK(judge_d69(d69_scenario, DeviceType::integrated, d69_limit_ms).verdict ==
        Verdict::pass);
  CHECK(judge_d69(d69_scenario, DeviceType::integrated, 41.7).verdict ==
        Verdict::fail);

  const Judgement unknown = judge_d69(d69_scenario, DeviceType::unknown, 50.0);
  CHECK(unknown.verdict == Verdict::fail);
  CHECK_THAT(std::string{unknown.reason}, ContainsSubstring("confirm"));

  for (const DeviceType other :
       {DeviceType::cpu, DeviceType::discrete, DeviceType::external,
        DeviceType::virtual_device}) {
    const Judgement j = judge_d69(d69_scenario, other, 50.0);
    CHECK(j.verdict == Verdict::not_applicable);
    CHECK(j.exceeds_limit);
  }
  const Judgement small =
      judge_d69(prototype_scenario, DeviceType::integrated, 50.0);
  CHECK(small.verdict == Verdict::not_applicable);
  CHECK(small.exceeds_limit);
  CHECK_THAT(std::string{d69_rule()}, ContainsSubstring("36.7"));
}

TEST_CASE("to_string names every enumerator", "[chart_bench][d69]") {
  CHECK(to_string(Verdict::pass) == "pass");
  CHECK(to_string(Verdict::fail) == "fail");
  CHECK(to_string(Verdict::not_applicable) == "not-applicable");
  CHECK(to_string(DeviceType::unknown) == "unknown");
  CHECK(to_string(DeviceType::integrated) == "integrated");
  CHECK(to_string(DeviceType::discrete) == "discrete");
  CHECK(to_string(DeviceType::external) == "external");
  CHECK(to_string(DeviceType::virtual_device) == "virtual");
  CHECK(to_string(DeviceType::cpu) == "cpu");
}
