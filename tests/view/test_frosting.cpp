// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// renders_on_gpu and frosting_enabled (docs/gui-design.md section 6.5). Run
// time, not STATIC_REQUIRE: RendererFacts holds a std::string, and libc++ 18
// does not make such a variant a literal type.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <string_view>

#include "mov/view/frosting.hpp"

namespace view = mov::view;

namespace {

using view::ContrastPreference;
using view::RendererFacts;
using view::RhiDeviceType;
using view::TranslucentPanels;
using view::WatchdogState;

RendererFacts device(RhiDeviceType type, std::string_view name) {
  return view::RhiDevice{.type = type, .name = std::string{name}};
}

}  // namespace

TEST_CASE("renders_on_gpu", "[view][frosting]") {
  CHECK(view::renders_on_gpu(
      device(RhiDeviceType::discrete, "NVIDIA GeForce RTX 4070")));
  CHECK(view::renders_on_gpu(device(RhiDeviceType::integrated, "Apple M2")));
  CHECK(view::renders_on_gpu(
      device(RhiDeviceType::unknown, "Mesa Intel(R) UHD Graphics 620")));
  CHECK(not view::renders_on_gpu(view::SoftwareAdaptation{}));
  CHECK(not view::renders_on_gpu(device(RhiDeviceType::cpu, "")));
  // llvmpipe on OpenGL reports an unknown device: named, case ignored.
  CHECK(not view::renders_on_gpu(
      device(RhiDeviceType::unknown, "llvmpipe (LLVM 15.0.7, 256 bits)")));
  CHECK(not view::renders_on_gpu(
      device(RhiDeviceType::unknown, "LLVMPIPE (LLVM 19.1.7, 256 bits)")));
  CHECK(not view::renders_on_gpu(
      device(RhiDeviceType::integrated, "Google SwiftShader")));
  CHECK(not view::renders_on_gpu(
      device(RhiDeviceType::unknown, "Microsoft Basic Render Driver")));
  CHECK(not view::renders_on_gpu(
      device(RhiDeviceType::unknown, "microsoft basic render driver")));
}

namespace {

/// The rule of docs/gui-design.md section 6.5, written out as its four
/// conditions, to check the function against every combination.
bool rule(TranslucentPanels setting, bool gpu, ContrastPreference contrast,
          WatchdogState watchdog) {
  const bool on_or_auto = setting != TranslucentPanels::off;
  const bool skips = setting == TranslucentPanels::on;
  return on_or_auto and (skips or gpu) and
         contrast != ContrastPreference::high_contrast and
         (skips or watchdog == WatchdogState::clear);
}

bool frosting_truth_table() {
  const std::array renderers{
      RendererFacts{view::SoftwareAdaptation{}},
      device(RhiDeviceType::cpu, "CPU"),
      device(RhiDeviceType::unknown, "llvmpipe (LLVM 15.0.7, 256 bits)"),
      device(RhiDeviceType::discrete, "AMD Radeon RX 7600"),
  };
  for (const auto setting : {TranslucentPanels::automatic,
                             TranslucentPanels::on, TranslucentPanels::off}) {
    for (const RendererFacts& renderer : renderers) {
      for (const auto contrast : {ContrastPreference::no_preference,
                                  ContrastPreference::high_contrast}) {
        for (const auto watchdog :
             {WatchdogState::clear, WatchdogState::tripped}) {
          if (view::frosting_enabled(setting, renderer, contrast, watchdog) !=
              rule(setting, view::renders_on_gpu(renderer), contrast,
                   watchdog)) {
            return false;
          }
        }
      }
    }
  }
  return true;
}

}  // namespace

TEST_CASE("frosting_enabled truth table", "[view][frosting]") {
  const auto gpu = [] { return device(RhiDeviceType::discrete, "GPU"); };
  constexpr auto no_pref = ContrastPreference::no_preference;
  constexpr auto high = ContrastPreference::high_contrast;
  CHECK(view::frosting_enabled(TranslucentPanels::automatic, gpu(), no_pref,
                               WatchdogState::clear));
  CHECK(not view::frosting_enabled(TranslucentPanels::automatic, gpu(), no_pref,
                                   WatchdogState::tripped));
  CHECK(not view::frosting_enabled(TranslucentPanels::automatic,
                                   view::SoftwareAdaptation{}, no_pref,
                                   WatchdogState::clear));
  CHECK(not view::frosting_enabled(TranslucentPanels::automatic, gpu(), high,
                                   WatchdogState::clear));
  // On skips the renderer and the watchdog, never the contrast.
  CHECK(view::frosting_enabled(TranslucentPanels::on,
                               view::SoftwareAdaptation{}, no_pref,
                               WatchdogState::tripped));
  CHECK(not view::frosting_enabled(TranslucentPanels::on, gpu(), high,
                                   WatchdogState::clear));
  CHECK(not view::frosting_enabled(TranslucentPanels::off, gpu(), no_pref,
                                   WatchdogState::clear));
  CHECK(frosting_truth_table());
}

TEST_CASE("an empty name is in every device name", "[view][frosting]") {
  CHECK(view::detail::contains_ignoring_case("llvmpipe", ""));
  CHECK(view::detail::contains_ignoring_case("", ""));
  CHECK(view::detail::contains_ignoring_case("Mesa LLVMpipe", "llvmPIPE"));
  CHECK(not view::detail::contains_ignoring_case("", "llvmpipe"));
}
