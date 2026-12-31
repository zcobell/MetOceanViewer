// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Layers of high-water marks, for the tests of the layers and of what shows
// them: the map's marks, the card and the legend.

#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <utility>
#include <vector>

#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/hwm_content.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::test::app {

[[nodiscard]] inline core::Length metres(double value) {
  return core::Length::in(value, core::LengthUnit::meter);
}

/// A mark observed at 2.77 m over ground at 0.50 m; `modeled` in metres, none
/// where the model is dry.
[[nodiscard]] inline core::HighWaterMark mark_at(
    core::LatLon at, std::optional<double> modeled) {
  return {.location = core::Location::make(at).value(),
          .ground = metres(0.5),
          .observed = metres(2.77),
          .modeled = modeled ? core::WetDry{core::Wet{metres(*modeled)}}
                             : core::WetDry{core::Dry{}}};
}

/// A mark observed at `observed` meters, as many tenths of a degree west of
/// 87° W.
[[nodiscard]] inline core::HighWaterMark observed_mark(
    double observed, std::optional<double> modeled) {
  core::HighWaterMark made =
      mark_at({.lat = 30.4, .lon = -87.0 - (observed / 10.0)}, modeled);
  made.observed = metres(observed);
  return made;
}

/// Five marks east of Pensacola, a tenth of a degree apart from north to south:
/// errors of +0.55, none (dry), −0.70, +0.60 and +1.80 m.
[[nodiscard]] inline std::vector<core::HighWaterMark> five_marks() {
  return {mark_at({.lat = 30.475, .lon = -87.17}, 3.32),
          mark_at({.lat = 30.375, .lon = -87.17}, std::nullopt),
          mark_at({.lat = 30.275, .lon = -87.17}, 2.07),
          mark_at({.lat = 30.175, .lon = -87.17}, 3.37),
          mark_at({.lat = 30.075, .lon = -87.17}, 4.57)};
}

/// Five marks west of 87° W on the line of Pensacola's latitude, observed at 1,
/// 2, 4 (dry), 3 and 5 m, a tenth of a degree for each meter; errors of +0.5,
/// −0.2, +0.2 and −0.1 m.
[[nodiscard]] inline std::vector<core::HighWaterMark> spread_marks() {
  return {observed_mark(1.0, 1.5), observed_mark(2.0, 1.8),
          observed_mark(4.0, std::nullopt), observed_mark(3.0, 3.2),
          observed_mark(5.0, 4.9)};
}

/// The layer `id` of a file "ivan_marks.csv" of `marks`, in the default classes
/// of `unit`.
[[nodiscard]] inline mov::app::HwmLayer hwm_layer(
    view::LayerId id, std::vector<core::HighWaterMark> marks,
    core::MarkUnit unit = core::MarkUnit::meter) {
  auto made = mov::app::HwmLayer::make(
      id, {.file = "ivan_marks.csv", .marks = std::move(marks), .unit = unit},
      core::ErrorClasses::defaults(unit));
  REQUIRE(made);
  return *std::move(made);
}

/// Adds `marks` to `projects` as a layer named `name`; its id.
inline view::LayerId add_marks(mov::app::ProjectLayerListModel& projects,
                               QString name,
                               std::vector<core::HighWaterMark> marks,
                               core::MarkUnit unit = core::MarkUnit::meter) {
  const view::LayerId id = projects.reserve_id();
  projects.add(std::move(name), hwm_layer(id, std::move(marks), unit));
  return id;
}

}  // namespace mov::test::app
