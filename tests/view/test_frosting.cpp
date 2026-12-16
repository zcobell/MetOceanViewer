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
using view::DeviceType;
using view::RendererFacts;
using view::TranslucentPanels;
using view::Watchdog;

RendererFacts device(DeviceType type, std::string_view name) {
  return view::RhiDevice{.type = type, .name = std::string{name}};
}

}  // namespace

TEST_CASE("renders_on_gpu", "[view][frosting]") {
  CHECK(view::renders_on_gpu(
      device(DeviceType::discrete, "NVIDIA GeForce RTX 4070")));
  CHECK(view::renders_on_gpu(device(DeviceType::integrated, "Apple M2")));
  CHECK(view::renders_on_gpu(
      device(DeviceType::unknown, "Mesa Intel(R) UHD Graphics 620")));
  CHECK(not view::renders_on_gpu(view::SoftwareAdaptation{}));
  CHECK(not view::renders_on_gpu(device(DeviceType::cpu, "")));
  // llvmpipe on OpenGL reports an unknown device: named, case ignored.
  CHECK(not view::renders_on_gpu(
      device(DeviceType::unknown, "llvmpipe (LLVM 15.0.7, 256 bits)")));
  CHECK(not view::renders_on_gpu(
      device(DeviceType::unknown, "LLVMPIPE (LLVM 19.1.7, 256 bits)")));
  CHECK(not view::renders_on_gpu(
      device(DeviceType::integrated, "Google SwiftShader")));
  CHECK(not view::renders_on_gpu(
      device(DeviceType::unknown, "Microsoft Basic Render Driver")));
  CHECK(not view::renders_on_gpu(
      device(DeviceType::unknown, "microsoft basic render driver")));
}

namespace {

/// The rule of docs/gui-design.md section 6.5, written out as its four
/// conditions, to check the function against every combination.
bool rule(TranslucentPanels setting, bool gpu, ContrastPreference contrast,
          Watchdog watchdog) {
  const bool on_or_auto = setting != TranslucentPanels::off;
  const bool skips = setting == TranslucentPanels::on;
  return on_or_auto and (skips or gpu) and
         contrast != ContrastPreference::high_contrast and
         (skips or watchdog == Watchdog::clear);
}

bool frosting_truth_table() {
  const std::array renderers{
      RendererFacts{view::SoftwareAdaptation{}},
      device(DeviceType::cpu, "CPU"),
      device(DeviceType::unknown, "llvmpipe (LLVM 15.0.7, 256 bits)"),
      device(DeviceType::discrete, "AMD Radeon RX 7600"),
  };
  for (const auto setting : {TranslucentPanels::automatic,
                             TranslucentPanels::on, TranslucentPanels::off}) {
    for (const RendererFacts& renderer : renderers) {
      for (const auto contrast : {ContrastPreference::no_preference,
                                  ContrastPreference::high_contrast}) {
        for (const auto watchdog : {Watchdog::clear, Watchdog::tripped}) {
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
  const auto gpu = [] { return device(DeviceType::discrete, "GPU"); };
  constexpr auto no_pref = ContrastPreference::no_preference;
  constexpr auto high = ContrastPreference::high_contrast;
  CHECK(view::frosting_enabled(TranslucentPanels::automatic, gpu(), no_pref,
                               Watchdog::clear));
  CHECK(not view::frosting_enabled(TranslucentPanels::automatic, gpu(), no_pref,
                                   Watchdog::tripped));
  CHECK(not view::frosting_enabled(TranslucentPanels::automatic,
                                   view::SoftwareAdaptation{}, no_pref,
                                   Watchdog::clear));
  CHECK(not view::frosting_enabled(TranslucentPanels::automatic, gpu(), high,
                                   Watchdog::clear));
  // On skips the renderer and the watchdog, never the contrast.
  CHECK(view::frosting_enabled(TranslucentPanels::on,
                               view::SoftwareAdaptation{}, no_pref,
                               Watchdog::tripped));
  CHECK(not view::frosting_enabled(TranslucentPanels::on, gpu(), high,
                                   Watchdog::clear));
  CHECK(not view::frosting_enabled(TranslucentPanels::off, gpu(), no_pref,
                                   Watchdog::clear));
  CHECK(frosting_truth_table());
}
