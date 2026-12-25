// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <optional>
#include <variant>

#include "mov/core/time.hpp"

/// The chart's time window and cursor (docs/chart-design.md section 5.4):
/// plain values, shared by a chart's surfaces and kept by Details beside
/// the display it installed.
namespace mov::view {

/// The least window width of any chart: 10 minutes, or 10 times the
/// smallest step among its series, hidden ones too, when that is longer.
inline constexpr core::Time::duration minimum_window_floor =
    std::chrono::minutes{10};

/// How far a zoom factor goes, each way: one zoom at most divides or
/// multiplies the width by a million.
inline constexpr double max_zoom_factor = 1e6;

/// The data span of a chart (K8), the window shown of it and the minimum
/// window width. Every operation keeps the window inside the span and its
/// width in [minimum_width, span width], and every one is total: no input
/// overflows, and a factor or fraction that is not finite changes
/// nothing.
///
/// Times are kept within +-core::max_abs_time_ms, where every millisecond
/// is an exact double: make and clamped_into clamp a span into it.
class Viewport {
 public:
  /// The whole `span` shown. `smallest_step` is the smallest median step
  /// among the chart's series, hidden ones too, so that hiding one never moves
  /// the window (nullopt when none has one; a step that is not
  /// positive counts as none). The minimum width is the larger of
  /// minimum_window_floor and 10 x smallest_step, and never more than the
  /// span: a one-sample chart (a span of 1 ms) has a minimum of 1 ms.
  [[nodiscard]] static Viewport make(
      core::TimeRange span,
      std::optional<core::Time::duration> smallest_step) noexcept;

  [[nodiscard]] core::TimeRange span() const noexcept { return span_; }
  [[nodiscard]] core::TimeRange window() const noexcept { return window_; }
  [[nodiscard]] core::Time::duration minimum_width() const noexcept {
    return minimum_;
  }
  /// Whether the window is the whole span.
  [[nodiscard]] bool at_full_span() const noexcept { return window_ == span_; }

  /// The window `factor` times as wide (below 1 zooms in), with `anchor`
  /// keeping its place on screen; an anchor outside the window is taken at
  /// the nearer edge. The factor is clamped to [1 / max_zoom_factor,
  /// max_zoom_factor]; one that is not finite or not positive changes
  /// nothing. The new width is clamped to [minimum_width, span width]
  /// before it becomes a duration, and the window then stops at the span's
  /// ends. Zooming out to 0.9999 of the span shows all of it, so that small
  /// steps in and as many out end where they began.
  [[nodiscard]] Viewport zoomed(core::Time anchor,
                                double factor) const noexcept;

  /// The window moved by `by`, keeping its width and stopping at the
  /// span's ends (so Home and End are a pan by the duration's limits).
  [[nodiscard]] Viewport panned(core::Time::duration by) const noexcept;

  /// The window moved by `fraction` of its width (a drag's translation as
  /// a share of the pane width; Page Down is 0.5), as panned. A fraction
  /// that is not finite changes nothing.
  [[nodiscard]] Viewport panned_by_fraction(double fraction) const noexcept;

  /// The window as wide as it is with its start at `begin`, moved inside the
  /// span.
  [[nodiscard]] Viewport starting_at(core::Time begin) const noexcept;

  /// The window with another start, or another end, and the other one kept. A
  /// time outside the span is its end there, and one too near the kept end, or
  /// past it, leaves the minimum width.
  [[nodiscard]] Viewport with_start(core::Time begin) const noexcept;
  [[nodiscard]] Viewport with_end(core::Time end) const noexcept;

  /// The whole span shown.
  [[nodiscard]] Viewport reset() const noexcept;

  /// This viewport over new content: its span and smallest step, as make.
  /// At full span it follows the new span; otherwise it keeps its window,
  /// its width clamped to the new minimum and span width, and moved
  /// inside the new span. A landing compare member and Chart's
  /// Keep use it.
  [[nodiscard]] Viewport clamped_into(
      core::TimeRange span,
      std::optional<core::Time::duration> smallest_step) const noexcept;

  /// The time at `fraction` of the window's width (0 its start, 1 its
  /// end), the fraction clamped to [0, 1]; NaN gives the start.
  [[nodiscard]] core::Time time_at(double fraction) const noexcept;

  /// Where `t` lies in the window, as a fraction of its width: 0 at its
  /// start, 1 at its end, outside [0, 1] beyond them. Finite for every t.
  [[nodiscard]] double fraction_of(core::Time t) const noexcept;

  friend bool operator==(const Viewport&, const Viewport&) = default;

 private:
  Viewport(core::TimeRange span, core::TimeRange window,
           core::Time::duration minimum) noexcept
      : span_{span}, window_{window}, minimum_{minimum} {}

  /// A window of `width` (in [minimum_, span width]) starting at `begin`,
  /// moved inside the span.
  [[nodiscard]] Viewport with_window(core::Time begin,
                                     core::Time::duration width) const noexcept;

  core::TimeRange span_;
  core::TimeRange window_;
  core::Time::duration minimum_;
};

/// No crosshair.
struct NoCursor {
  friend constexpr bool operator==(NoCursor, NoCursor) = default;
};

/// The crosshair follows the pointer, at this fraction of the window's width
/// (0 its start, 1 its end). A place on the screen, not a time: a pan or new
/// content under a resting pointer leaves the crosshair under it.
struct PointerAt {
  double fraction;
  friend constexpr bool operator==(PointerAt, PointerAt) = default;
};

/// The crosshair was moved from the keyboard, to the sample of the primary
/// series at this time (docs/chart-design.md section 5.7). A time and not an
/// index: new content cannot leave it out of range.
struct KeyedAt {
  core::Time at;
  friend constexpr bool operator==(KeyedAt, KeyedAt) = default;
};

/// Where a surface's crosshair is.
using Cursor = std::variant<NoCursor, PointerAt, KeyedAt>;

}  // namespace mov::view
