// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>

#include "mov/core/series_settings.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/line_style.hpp"

namespace mov::view {

/// What a layer's stations are to the user: a model run, or what was measured.
enum class LayerRole : std::uint8_t { model, observations };

/// The user's settings of a layer of stations (docs/phase6-design.md section
/// 2.2). Its data do not have them, so changing one reads and copies nothing.
///
/// Any role goes with any color and any series, so there is no make here: what
/// can be wrong is in `series`, which checks itself against the file. That is
/// also the part a station's series depend on, so a display's identity has it
/// alone (app::ProjectSeries): a new color derives nothing again.
struct StationSettings {
  LayerRole role;
  LayerColor color;
  /// How the charts draw its lines. A run's water level has the role `observed`
  /// (InputRole, SeriesRole) as a gauge's has, so it is as wide as an observed
  /// line; `role` above does not change that.
  LineStyle line;
  core::SeriesSettings series;
  friend bool operator==(const StationSettings&,
                         const StationSettings&) = default;
};

}  // namespace mov::view
