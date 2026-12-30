// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A CO-OPS station in a ShellRig (shell_rig.hpp), selected and its chart
// drawn: for the tests of what the shell does with a chart (test_shell.cpp,
// test_export_dialog.cpp).

#include <QObject>
#include <QQuickItem>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/details.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/selection.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/station_ref.hpp"
#include "shell_rig.hpp"

namespace mov::test {

/// A CO-OPS layer of `stations`, by default the four of mov/test/catalogs.hpp.
inline mov::app::SharedLayer<core::provider::Coops> four_coops_layer(
    std::string_view stations = four_coops_stations) {
  auto read = io::parse_station_catalog(
      catalog_text("noaa_coops", stations),
      core::Time{std::chrono::sys_days{std::chrono::year{2030} / 1 / 1}}, {});
  REQUIRE(read.has_value());
  auto* const catalog =
      std::get_if<io::Catalog<core::provider::Coops>>(&read->value);
  REQUIRE(catalog != nullptr);
  auto built = mov::app::build_layer<core::provider::Coops>(
      std::make_shared<const io::Catalog<core::provider::Coops>>(
          std::move(*catalog)));
  REQUIRE(built.has_value());
  return *std::move(built);
}

/// Selects a CO-OPS station, by default 8729840 (Pensacola), which shows
/// Details.
inline void select_a_station(ShellRig& rig, const char* station = "8729840") {
  const auto id = core::StationId<core::provider::Coops>::make(station);
  REQUIRE(id.has_value());
  rig.state().selection()->select(
      view::CatalogRef<core::provider::Coops>{.id = *id});
}

/// A number of the shell's MapLayout.
inline double layout_number(const ShellRig& rig, const char* name) {
  const auto* const layout =
      rig.shell().property("mapLayout").value<QObject*>();
  REQUIRE(layout != nullptr);
  const QVariant value = layout->property(name);
  INFO("mapLayout." << name);
  REQUIRE(value.isValid());
  return value.toDouble();
}

/// Whether the Details chart is on the screen as a user finds it: its plots
/// stand where they stay, and take a press over their whole height. That height
/// is the panes' column's, which only the next frame's polish gives it: after
/// the chart has its size, but before a frame has shown it.
inline bool chart_takes_a_press(const QuickHarness& harness) {
  const auto* const chart = harness.find("detailsChart");
  const auto* const plots = harness.find("chartGestures");
  return chart != nullptr and plots != nullptr and
         chart->property("settled").toBool() and plots->width() > 0 and
         plots->height() > 0;
}

/// Selects a gauge and waits until its chart is drawn and takes a press, in a
/// card as tall as it asks to be, which it is once it asks for the whole chart.
inline void open_chart(ShellRig& rig, const char* station) {
  select_a_station(rig, station);
  const QQuickItem* const frame = item_named(rig.harness, "detailsFrame");
  REQUIRE(drive_until(
      [&] {
        const auto* const chart = rig.harness.find("detailsChart");
        return rig.state().details()->kind() ==
                   mov::app::Details::Kind::Ready and
               chart != nullptr and
               rig.state().details()->chart()->panel()->panes()->rowCount({}) >
                   0 and
               chart->height() == chart->implicitHeight() and
               frame->implicitHeight() >=
                   chart->mapToItem(frame, {0, chart->height()}).y() and
               chart_takes_a_press(rig.harness);
      },
      std::chrono::seconds{30}));
}

}  // namespace mov::test
