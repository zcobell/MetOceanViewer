// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ratio>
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

/// Whether cards are frosted, as the user set it: the
/// `appearance/translucentPanels` setting (docs/gui-design.md section 4.10),
/// whose key G8 adds.
enum class TranslucentPanels : std::uint8_t { automatic, on, off };

/// QRhiDriverInfo::DeviceType.
enum class RhiDeviceType : std::uint8_t {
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
  RhiDeviceType type;
  /// The driver's device name (QRhiDriverInfo::deviceName), as reported.
  std::string name;
  friend constexpr bool operator==(const RhiDevice&,
                                   const RhiDevice&) = default;
};

/// What the scene graph renders with, read once it is initialized.
using RendererFacts = std::variant<SoftwareAdaptation, RhiDevice>;

/// Qt::ContrastPreference. Never a setting: the platform's, read when it
/// changes.
enum class ContrastPreference : std::uint8_t { no_preference, high_contrast };

/// Whether the frame watchdog has tripped (watchdog_trips). Never a
/// setting: it lasts one session, and G8 holds it as a latch that only
/// trips (docs/gui-design.md section 6.5).
enum class WatchdogState : std::uint8_t { clear, tripped };

/// Device names of software rasterizers that report a device type other
/// than cpu: Mesa's llvmpipe reports UnknownDevice on OpenGL
/// (docs/gui-design.md section 2.1). Matched as substrings, ASCII case
/// ignored.
inline constexpr std::array<std::string_view, 3> software_device_names{
    "llvmpipe", "SwiftShader", "Basic Render Driver"};

namespace detail {

/// Whether `part` occurs in `text`, ASCII case ignored. An empty part
/// occurs in every text.
[[nodiscard]] constexpr bool contains_ignoring_case(
    std::string_view text, std::string_view part) noexcept {
  const auto same = [](char a, char b) {
    return core::ascii::to_lower(a) == core::ascii::to_lower(b);
  };
  return part.empty() or not std::ranges::search(text, part, same).empty();
}

}  // namespace detail

/// Whether the renderer draws on a GPU: not the software adaptation, not a
/// cpu device, and not a device named like a software rasterizer.
// std::visit throws only on a valueless variant.
// NOLINTNEXTLINE(bugprone-exception-escape)
[[nodiscard]] constexpr bool renders_on_gpu(
    const RendererFacts& renderer) noexcept {
  return std::visit(
      core::Overloaded{[](SoftwareAdaptation) { return false; },
                       [](const RhiDevice& device) {
                         return device.type != RhiDeviceType::cpu and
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
                                              WatchdogState watchdog) noexcept {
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
  return renders_on_gpu(renderer) and watchdog == WatchdogState::clear;
}

/// The clock frames are timed on: the render thread's monotonic timer, of
/// any origin (the ui reads QElapsedTimer). A tag that keeps frame times
/// apart from every other clock's; the view never reads it.
struct FrameClock {
  using rep = std::int64_t;
  using period = std::nano;
  using duration = std::chrono::nanoseconds;
  using time_point = std::chrono::time_point<FrameClock, duration>;
  static constexpr bool is_steady = true;
};

/// One frame the map rendered while it moved, frosted, timed on the render
/// thread.
struct FrameSample {
  /// When the frame began.
  FrameClock::time_point began;
  /// What rendering it cost: CPU time plus the GPU time, when known.
  std::chrono::nanoseconds cost;
  friend constexpr bool operator==(const FrameSample&,
                                   const FrameSample&) = default;
};

// Provisional: GH2 checks the three against the frost costs on real
// hardware (docs/gui-design.md section 9).
/// How much movement the watchdog judges at once.
inline constexpr std::chrono::milliseconds watchdog_window{2000};
/// A pause between frames longer than this is idle, not movement. The view
/// discounts idle gaps; the ui posts every sample.
inline constexpr std::chrono::milliseconds watchdog_idle_gap{100};
/// The render cost a frame may take.
inline constexpr std::chrono::milliseconds watchdog_frame_budget{25};

namespace detail {

/// The movement from one frame to the next: the time between them when
/// the later began after the earlier, by at most watchdog_idle_gap; zero
/// for an idle gap or a clock that went back. Total: the two are ordered
/// first and their difference taken in uint64, where it is exact.
[[nodiscard]] constexpr std::uint64_t movement_ns(
    const FrameSample& earlier, const FrameSample& later) noexcept {
  const std::int64_t from = earlier.began.time_since_epoch().count();
  const std::int64_t to = later.began.time_since_epoch().count();
  if (to <= from) {
    return 0;
  }
  const std::uint64_t step =
      static_cast<std::uint64_t>(to) - static_cast<std::uint64_t>(from);
  constexpr auto idle_ns = static_cast<std::uint64_t>(
      std::chrono::nanoseconds{watchdog_idle_gap}.count());
  return step <= idle_ns ? step : 0;
}

}  // namespace detail

/// The frames the watchdog judges: the shortest run of latest samples whose
/// movement reaches watchdog_window, or none when all of `samples` hold
/// less. `samples` are in the order the frames were drawn (not checked:
/// out of order they give another window, never undefined behavior).
/// Movement is the time from one frame to the next, counted only when it
/// is positive and at most watchdog_idle_gap: a pause in the drag, or a
/// clock that went back, adds none.
///
/// Retention: a caller may drop every sample before the window, since
/// samples added later only move it forward. O(window size), no
/// allocation.
[[nodiscard]] constexpr std::span<const FrameSample> judged_frames(
    std::span<const FrameSample> samples) noexcept {
  constexpr auto window_ns = static_cast<std::uint64_t>(
      std::chrono::nanoseconds{watchdog_window}.count());
  std::uint64_t moved = 0;
  // From the latest frame back; each step is at most the idle gap, so the
  // sum stays far below 2^64.
  for (std::size_t first = samples.size(); first > 1; --first) {
    moved += detail::movement_ns(samples[first - 2], samples[first - 1]);
    if (moved >= window_ns) {
      return samples.subspan(first - 2);
    }
  }
  return {};
}

/// Whether the frame watchdog trips (docs/gui-design.md section 6.5): the
/// lower median of the render costs in judged_frames(samples) exceeds
/// watchdog_frame_budget, that is, more than half those frames cost more.
/// It does not trip on fewer than watchdog_window of movement. It judges
/// render cost, not frame intervals, so a slow drag on a fast GPU, or GUI
/// stalls that bunch frames, cannot trip it. Same precondition and cost as
/// judged_frames.
[[nodiscard]] constexpr bool watchdog_trips(
    std::span<const FrameSample> samples) noexcept {
  const std::span<const FrameSample> window = judged_frames(samples);
  const auto costly = std::ranges::count_if(window, [](const FrameSample& s) {
    return s.cost > watchdog_frame_budget;
  });
  return not window.empty() and
         static_cast<std::size_t>(costly) * 2 > window.size();
}

}  // namespace mov::view
