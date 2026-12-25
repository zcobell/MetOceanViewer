// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks: compile-time in mov_chart_bench_tests_constexpr,
// run-time in mov_chart_bench_tests_relaxed_constexpr (see mov_add_test in
// tests/CMakeLists.txt).

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <string_view>

#include "bench_core.hpp"
#include "scenario.hpp"

namespace {

using namespace mov::bench;

// A run D69 judges, passing; each test changes one thing.
constexpr D69Input judged{.scenario = d69_scenario,
                          .parts = Parts::chart,
                          .device = DeviceType::integrated,
                          .declared = std::nullopt,
                          .app_api = true,
                          .screen_hz = 60.0,
                          .disturbed = false,
                          .special_run = false,
                          .plan = gh1_plan,
                          .pixel_ratio = 2.0,
                          .optimized = true,
                          .hardened = false,
                          .p95_interval_ms = 20.0};

constexpr D69Input with_p95(double ms) {
  D69Input input = judged;
  input.p95_interval_ms = ms;
  return input;
}

constexpr Verdict verdict_with_device(DeviceType device,
                                      std::optional<DeviceType> declared) {
  D69Input input = judged;
  input.device = device;
  input.declared = declared;
  return judge_d69(input).verdict;
}

constexpr Verdict verdict_at(double screen_hz) {
  D69Input input = judged;
  input.screen_hz = screen_hz;
  return judge_d69(input).verdict;
}

}  // namespace

TEST_CASE("judge_d69 passes and fails on the limit", "[chart_bench][d69]") {
  STATIC_REQUIRE(judge_d69(judged) == Judgement{.verdict = Verdict::pass,
                                                .exceeds_limit = false,
                                                .reason = "within the limit"});
  // A 60 Hz display's 30 fps step passes, its 24 fps step fails.
  STATIC_REQUIRE(judge_d69(with_p95(33.3)).verdict == Verdict::pass);
  STATIC_REQUIRE(judge_d69(with_p95(d69.limit_ms)).verdict == Verdict::pass);
  STATIC_REQUIRE(judge_d69(with_p95(41.7)).verdict == Verdict::fail);
  STATIC_REQUIRE(judge_d69(with_p95(41.7)).exceeds_limit);
}

TEST_CASE("judge_d69 judges D69's data set with outages, the whole chart",
          "[chart_bench][d69]") {
  STATIC_REQUIRE(d69.scenario == scenarios.front());
  constexpr auto with_scenario = [](const Scenario& scenario) {
    D69Input input = with_p95(50.0);
    input.scenario = scenario;
    return judge_d69(input);
  };
  STATIC_REQUIRE(with_scenario(scenarios[1]).verdict ==
                 Verdict::not_applicable);
  STATIC_REQUIRE(with_scenario(scenarios[1]).exceeds_limit);
  constexpr auto with_parts = [](Parts parts) {
    D69Input input = judged;
    input.parts = parts;
    return judge_d69(input).verdict;
  };
  STATIC_REQUIRE(with_parts(Parts::lines) == Verdict::not_applicable);
  STATIC_REQUIRE(with_parts(Parts::expanded) == Verdict::not_applicable);
  constexpr auto other_api = [] {
    D69Input input = judged;
    input.app_api = false;
    return judge_d69(input).verdict;
  };
  STATIC_REQUIRE(other_api() == Verdict::not_applicable);
}

TEST_CASE("judge_d69 judges an integrated GPU, declared or reported",
          "[chart_bench][d69]") {
  STATIC_REQUIRE(verdict_with_device(DeviceType::unknown, std::nullopt) ==
                 Verdict::unconfirmed);
  STATIC_REQUIRE(verdict_with_device(DeviceType::unknown,
                                     DeviceType::integrated) == Verdict::pass);
  STATIC_REQUIRE(
      verdict_with_device(DeviceType::unknown, DeviceType::discrete) ==
      Verdict::not_applicable);
  // The declared type decides over the driver's.
  STATIC_REQUIRE(verdict_with_device(DeviceType::discrete,
                                     DeviceType::integrated) == Verdict::pass);
  STATIC_REQUIRE(
      verdict_with_device(DeviceType::integrated, DeviceType::discrete) ==
      Verdict::not_applicable);
  // A software renderer is never judged, whatever is declared.
  STATIC_REQUIRE(verdict_with_device(DeviceType::cpu, DeviceType::integrated) ==
                 Verdict::not_applicable);
  STATIC_REQUIRE(verdict_with_device(DeviceType::external, std::nullopt) ==
                 Verdict::not_applicable);
  STATIC_REQUIRE(verdict_with_device(DeviceType::virtual_device,
                                     std::nullopt) == Verdict::not_applicable);
}

TEST_CASE("judge_d69 judges at 60 or 120 Hz only", "[chart_bench][d69]") {
  STATIC_REQUIRE(verdict_at(60.0) == Verdict::pass);
  STATIC_REQUIRE(verdict_at(59.94) == Verdict::pass);
  STATIC_REQUIRE(verdict_at(61.0) == Verdict::pass);
  STATIC_REQUIRE(verdict_at(120.0) == Verdict::pass);
  STATIC_REQUIRE(verdict_at(119.88) == Verdict::pass);
  STATIC_REQUIRE(verdict_at(144.0) == Verdict::unconfirmed);
  STATIC_REQUIRE(verdict_at(75.0) == Verdict::unconfirmed);
  STATIC_REQUIRE(verdict_at(58.5) == Verdict::unconfirmed);
  STATIC_REQUIRE(verdict_at(0.0) == Verdict::unconfirmed);
}

TEST_CASE("judge_d69 leaves a disturbed or special run unconfirmed",
          "[chart_bench][d69]") {
  constexpr auto disturbed = [] {
    D69Input input = judged;
    input.disturbed = true;
    return judge_d69(input).verdict;
  };
  constexpr auto special = [] {
    D69Input input = judged;
    input.special_run = true;
    return judge_d69(input).verdict;
  };
  STATIC_REQUIRE(disturbed() == Verdict::unconfirmed);
  STATIC_REQUIRE(special() == Verdict::unconfirmed);
}

TEST_CASE("judge_d69 leaves a run that is not GH1's unconfirmed",
          "[chart_bench][d69]") {
  constexpr auto with = [](auto change) {
    D69Input input = judged;
    change(input);
    return judge_d69(input).verdict;
  };
  constexpr Verdict no = Verdict::unconfirmed;
  STATIC_REQUIRE(with([](D69Input& i) { i.plan.size.width = 200; }) == no);
  STATIC_REQUIRE(with([](D69Input& i) { i.plan.size.height = 719; }) == no);
  STATIC_REQUIRE(with([](D69Input& i) { i.plan.frames = 3; }) == no);
  STATIC_REQUIRE(with([](D69Input& i) { i.plan.warmup_frames = 0; }) == no);
  STATIC_REQUIRE(with([](D69Input& i) { i.plan.runs = 1; }) == no);
  STATIC_REQUIRE(with([](D69Input& i) { i.pixel_ratio = 1.0; }) == no);
  STATIC_REQUIRE(with([](D69Input& i) { i.pixel_ratio = 1.5; }) == no);
  STATIC_REQUIRE(with([](D69Input& i) { i.optimized = false; }) == no);
  STATIC_REQUIRE(with([](D69Input& i) { i.hardened = true; }) == no);
  // More of it is as good.
  STATIC_REQUIRE(with([](D69Input& i) { i.plan.frames = 6'000; }) ==
                 Verdict::pass);
  STATIC_REQUIRE(with([](D69Input& i) { i.pixel_ratio = 3.0; }) ==
                 Verdict::pass);
}

TEST_CASE("is_optimized knows CMake's configurations", "[chart_bench][d69]") {
  STATIC_REQUIRE(is_optimized("Release"));
  STATIC_REQUIRE(is_optimized("RelWithDebInfo"));
  STATIC_REQUIRE(not is_optimized("Debug"));
  STATIC_REQUIRE(not is_optimized(""));
}

TEST_CASE("d69_rule states the rule's constants", "[chart_bench][d69]") {
  STATIC_REQUIRE(d69_rule().contains(d69_limit_text));
  STATIC_REQUIRE(d69_rule().contains("outages"));
  STATIC_REQUIRE(d69_rule().contains("chart alone"));
  STATIC_REQUIRE(d69_rule().contains("--device-type"));
  STATIC_REQUIRE(detail::mentions(d69_rule(), d69.scenario.samples));
  STATIC_REQUIRE(detail::mentions("x 525600 y", 525'600));
  STATIC_REQUIRE(not detail::mentions("x 52560 y", 525'600));
  STATIC_REQUIRE(detail::mentions("0", 0));
  STATIC_REQUIRE(detail::decimal_value("36.7") == 36.7);
  STATIC_REQUIRE(detail::decimal_value("42") == 42.0);
}

TEST_CASE("classify_device spots software renderers", "[chart_bench][d69]") {
  STATIC_REQUIRE(classify_device(DeviceType::unknown,
                                 "llvmpipe (LLVM 17.0.6, 256 bits)") ==
                 DeviceType::cpu);
  STATIC_REQUIRE(
      classify_device(DeviceType::unknown, "Microsoft Basic Render Driver") ==
      DeviceType::cpu);
  STATIC_REQUIRE(classify_device(DeviceType::integrated,
                                 "SwiftShader Device") == DeviceType::cpu);
  STATIC_REQUIRE(classify_device(DeviceType::unknown, "LLVMPIPE") ==
                 DeviceType::cpu);
  STATIC_REQUIRE(classify_device(DeviceType::unknown, "Mesa lavapipe") ==
                 DeviceType::cpu);
  STATIC_REQUIRE(classify_device(DeviceType::integrated, "Apple M2") ==
                 DeviceType::integrated);
  STATIC_REQUIRE(classify_device(DeviceType::unknown,
                                 "Mesa Intel(R) UHD Graphics 620 (KBL GT2)") ==
                 DeviceType::unknown);
  STATIC_REQUIRE(classify_device(DeviceType::unknown, "") ==
                 DeviceType::unknown);
}

TEST_CASE("the app's graphics API per platform", "[chart_bench][options]") {
  STATIC_REQUIRE(app_graphics_api(Platform::macos) == GraphicsApi::metal);
  STATIC_REQUIRE(app_graphics_api(Platform::windows) == GraphicsApi::opengl);
  STATIC_REQUIRE(app_graphics_api(Platform::other) == GraphicsApi::opengl);
  STATIC_REQUIRE(resolve(GraphicsApi::app, Platform::windows) ==
                 GraphicsApi::opengl);
  STATIC_REQUIRE(resolve(GraphicsApi::direct3d11, Platform::windows) ==
                 GraphicsApi::direct3d11);
  STATIC_REQUIRE(resolve(GraphicsApi::app, this_platform()) !=
                 GraphicsApi::app);
}

TEST_CASE("hover_fraction sweeps inside the plot", "[chart_bench][camera]") {
  STATIC_REQUIRE(hover_fraction(0.0) == 0.05);
  STATIC_REQUIRE(hover_fraction(1.0 / 6.0) > 0.9);
  STATIC_REQUIRE(hover_fraction(-1.0) == hover_fraction(0.0));
  STATIC_REQUIRE(hover_fraction(0.1) > 0.05);
  STATIC_REQUIRE(hover_fraction(0.1) < 0.95);
}

TEST_CASE("to_string names every enumerator", "[chart_bench][options]") {
  STATIC_REQUIRE(to_string(Verdict::pass) == "pass");
  STATIC_REQUIRE(to_string(Verdict::fail) == "fail");
  STATIC_REQUIRE(to_string(Verdict::unconfirmed) == "unconfirmed");
  STATIC_REQUIRE(to_string(Verdict::not_applicable) == "not-applicable");
  STATIC_REQUIRE(to_string(DeviceType::unknown) == "unknown");
  STATIC_REQUIRE(to_string(DeviceType::integrated) == "integrated");
  STATIC_REQUIRE(to_string(DeviceType::discrete) == "discrete");
  STATIC_REQUIRE(to_string(DeviceType::external) == "external");
  STATIC_REQUIRE(to_string(DeviceType::virtual_device) == "virtual");
  STATIC_REQUIRE(to_string(DeviceType::cpu) == "cpu");
  STATIC_REQUIRE(to_string(Gaps::none) == "none");
  STATIC_REQUIRE(to_string(Gaps::outages) == "outages");
  STATIC_REQUIRE(to_string(Gaps::six_hourly) == "six-hourly");
  STATIC_REQUIRE(to_string(Gaps::daily) == "daily");
  STATIC_REQUIRE(to_string(Gaps::alternate) == "alternate");
  STATIC_REQUIRE(to_string(Parts::chart) == "chart");
  STATIC_REQUIRE(to_string(Parts::lines) == "lines");
  STATIC_REQUIRE(to_string(Parts::expanded) == "expanded");
  STATIC_REQUIRE(to_string(GraphicsApi::direct3d11) == "d3d11");
  STATIC_REQUIRE(to_int(ExitCode::ok) == 0);
  STATIC_REQUIRE(to_int(ExitCode::stalled) == 3);
  STATIC_REQUIRE(to_int(ExitCode::interrupted) == 4);
}
