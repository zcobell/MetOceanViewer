// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Details' "Also here" (AlsoHereRow.qml; docs/gui-design.md §4.7, decision
// 154) on the Shell: the one other station at the selected one's place on a
// button that selects it, two in a list, and none, which takes no room.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <variant>

#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/station_ref.hpp"
#include "shell_rig.hpp"
#include "station_rig.hpp"

using namespace mov::test;

namespace {

using mov::core::provider::Coops;
using mov::core::provider::Ndbc;

/// NDBC's stations `stations`, which each stand on Pensacola's gauge.
void install_ndbc(ShellRig& rig, const std::string& stations) {
  auto read = mov::io::parse_station_catalog(
      catalog_text("ndbc", stations),
      mov::core::Time{std::chrono::sys_days{std::chrono::year{2030} / 1 / 1}},
      {});
  REQUIRE(read.has_value());
  auto* const catalog = std::get_if<mov::io::Catalog<Ndbc>>(&read->value);
  REQUIRE(catalog != nullptr);
  auto built = mov::app::build_layer<Ndbc>(
      std::make_shared<const mov::io::Catalog<Ndbc>>(std::move(*catalog)));
  REQUIRE(built.has_value());
  rig.state().stationLayers()->install<Ndbc>(*std::move(built));
}

const std::string twin =
    R"({"id":"PCLF1","name":"8729840 - Pensacola, FL","lon":-87.2112,"lat":30.4044,"ndbc":{"platform_type":"fixed"}})";
const std::string buoy =
    R"({"id":"PNSB1","name":"Pensacola buoy","lon":-87.2112,"lat":30.4044,"ndbc":{"platform_type":"buoy"}})";

[[nodiscard]] mov::view::StationRef ndbc(const char* id) {
  return mov::view::CatalogRef<Ndbc>{.id = providers::station<Ndbc>(id)};
}

}  // namespace

TEST_CASE("Details names the one other station here and selects it",
          "[ui][details][also-here]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  rig.state().stationLayers()->install<Coops>(four_coops_layer());
  install_ndbc(rig, twin);
  select_a_station(rig);
  const QQuickItem& button = *item_named(rig.harness, "alsoHereButton");
  CHECK(button.isVisible());
  CHECK(rig.harness.accessibility_tree().contains(
      QStringLiteral("Button \"Also here: NDBC PCLF1 · Fixed stations\"")));
  tab_to(rig.harness, button);
  CHECK(focus_ring_shown(button));
  rig.harness.press_key(Qt::Key_Return);
  CHECK(rig.state().selection()->station() == ndbc("PCLF1"));
  // The way back, on the same button, which keeps the focus.
  CHECK(button.property("text").toString().startsWith(
      QStringLiteral("NOAA CO-OPS 8729840")));
  CHECK(button.hasActiveFocus());
  rig.harness.click(button);
  CHECK(rig.state().selection()->station() != ndbc("PCLF1"));
}

TEST_CASE("Details lists two or more other stations here",
          "[ui][details][also-here]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  rig.state().stationLayers()->install<Coops>(four_coops_layer());
  install_ndbc(rig, twin + "," + buoy);
  select_a_station(rig);
  const QQuickItem& button = *item_named(rig.harness, "alsoHereButton");
  CHECK(button.property("text") == QStringLiteral("2 stations"));
  rig.harness.click(button);
  const QObject& list = *popup_named(rig.harness, "alsoHereList");
  REQUIRE(wait_until_opened(list));
  check_drawn_in_window(rig.harness, list);
  rig.harness.press_key(Qt::Key_Down);
  rig.harness.press_key(Qt::Key_Return);
  CHECK(rig.state().selection()->station() == ndbc("PNSB1"));
  CHECK(wait_until_closed(list));
}

TEST_CASE("Details without another station here has no row for it",
          "[ui][details][also-here]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  rig.state().stationLayers()->install<Coops>(four_coops_layer());
  select_a_station(rig);
  CHECK_FALSE(item_named(rig.harness, "alsoHereRow")->isVisible());
}
