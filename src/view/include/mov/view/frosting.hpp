// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/ascii.hpp"
#include "mov/core/overloaded.hpp"

/// When cards are frosted (docs/gui-design.md section 6.5, decision 65):
/// the rule over the setting, the renderer, the contrast preference and the
/// frame watchdog, and the watchdog's own decision. ui::RenderEnvironment
/// gathers the facts; these functions decide.
namespace mov::view {

/// The `appearance/translucentPanels` setting (docs/gui-design.md section
/// 4.10).
enum class TranslucentPanels : std::uint8_t { automatic, on, off };

/// QRhiDriverInfo::DeviceType.
enum class DeviceType : std::uint8_t {
  unknown,
  integrated,
  discrete,
  external,
  virtual_device,
  cpu,
};

/// Qt Quick's software adaptation (`graphicsApi()` is `Software`): there is
/// no RHI, so no driver to describe.
struct SoftwareAdaptation {
  friend constexpr bool operator==(SoftwareAdaptation,
                                   SoftwareAdaptation) = default;
};

/// The RHI's device (`rhi()->driverInfo()`).
struct RhiDevice {
  DeviceType type;
  /// The driver's device name (QRhiDriverInfo::deviceName), as reported.
  std::string name;
  friend constexpr bool operator==(const RhiDevice&,
                                   const RhiDevice&) = default;
};

/// What the scene graph renders with, read once it is initialized.
using RendererFacts = std::variant<SoftwareAdaptation, RhiDevice>;

/// Qt::ContrastPreference.
enum class ContrastPreference : std::uint8_t { no_preference, high_contrast };

/// Whether the frame watchdog has tripped this session (watchdog_trips).
enum class Watchdog : std::uint8_t { clear, tripped };

/// Device names of software rasterizers that report a device type other
/// than cpu: Mesa's llvmpipe reports UnknownDevice on OpenGL
/// (docs/gui-design.md section 2.1). Matched as substrings, ASCII case
/// ignored.
inline constexpr std::array<std::string_view, 3> software_device_names{
    "llvmpipe", "SwiftShader", "Basic Render Driver"};

namespace detail {

[[nodiscard]] constexpr bool contains_ignoring_case(
    std::string_view text, std::string_view part) noexcept {
  const auto same = [](char a, char b) {
    return core::ascii::to_lower(a) == core::ascii::to_lower(b);
  };
  return not std::ranges::search(text, part, same).empty();
}

}  // namespace detail

/// Whether the renderer draws on a GPU: not the software adaptation, not a
/// cpu device, and not a device named like a software rasterizer.
[[nodiscard]] constexpr bool renders_on_gpu(
    const RendererFacts& renderer) noexcept {
  return std::visit(
      core::Overloaded{[](SoftwareAdaptation) { return false; },
                       [](const RhiDevice& device) {
                         return device.type != DeviceType::cpu and
                                std::ranges::none_of(
                                    software_device_names,
                                    [&](std::string_view name) {
                                      return detail::contains_ignoring_case(
                                          device.name, name);
                                    });
                       }},
      renderer);
}

/// Whether cards are frosted (docs/gui-design.md section 6.5): Off never;
/// On unless the user asks for high contrast; Automatic also needs a GPU
/// renderer and a watchdog that has not tripped.
[[nodiscard]] constexpr bool frosting_enabled(TranslucentPanels setting,
                                              const RendererFacts& renderer,
                                              ContrastPreference contrast,
                                              Watchdog watchdog) noexcept {
  if (contrast == ContrastPreference::high_contrast) {
    return false;
  }
  switch (setting) {
    case TranslucentPanels::off:
      return false;
    case TranslucentPanels::on:
      return true;
    case TranslucentPanels::automatic:
      break;
  }
  return renders_on_gpu(renderer) and watchdog == Watchdog::clear;
}

/// One frame the map rendered while it moved, frosted, timed on the render
/// thread.
struct FrameSample {
  /// When the frame began, on a monotonic clock (any origin).
  std::chrono::nanoseconds began;
  /// What rendering it cost: CPU time plus the GPU time, when known.
  std::chrono::nanoseconds cost;
  friend constexpr bool operator==(const FrameSample&,
                                   const FrameSample&) = default;
};

/// How much movement the watchdog judges at once.
inline constexpr std::chrono::milliseconds watchdog_window{2000};
/// A pause between frames longer than this is idle, not movement.
inline constexpr std::chrono::milliseconds watchdog_idle_gap{100};
/// The render cost a frame may take.
inline constexpr std::chrono::milliseconds watchdog_frame_budget{25};

/// Whether the frame watchdog trips (docs/gui-design.md section 6.5): the
/// median render cost over the latest watchdog_window of movement exceeds
/// watchdog_frame_budget, that is, more than half those frames cost more.
///
/// `samples` are in the order they were taken. Movement is the time from
/// one frame to the next, counted only when it is positive and at most
/// watchdog_idle_gap: a pause in the drag, or a clock that went back, adds
/// none. The window is the shortest run of latest frames whose movement
/// reaches watchdog_window; with less movement than that in all of
/// `samples`, the watchdog does not trip. It judges render cost, not frame
/// intervals, so a slow drag on a fast GPU, or GUI stalls that bunch
/// frames, cannot trip it.
[[nodiscard]] constexpr bool watchdog_trips(
    std::span<const FrameSample> samples) noexcept {
  std::chrono::nanoseconds moved{0};
  // From the latest frame back, until the window's movement is reached.
  for (std::size_t first = samples.size(); first > 1; --first) {
    const auto step = samples[first - 1].began - samples[first - 2].began;
    if (step > std::chrono::nanoseconds{0} and step <= watchdog_idle_gap) {
      moved += step;
    }
    if (moved >= watchdog_window) {
      const auto window = samples.subspan(first - 2);
      const auto costly = std::ranges::count_if(
          window,
          [](const FrameSample& s) { return s.cost > watchdog_frame_budget; });
      return static_cast<std::size_t>(costly) * 2 > window.size();
    }
  }
  return false;
}

}  // namespace mov::view
