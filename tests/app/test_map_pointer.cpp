// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapPointer (docs/gui-design.md §4.1, §5.3, §5.5): a tap selects the
// station under the pointer, the top layer's where markers overlap, and
// clears the selection on empty map, unless its press closed a popover or a
// menu; a hover makes the station hovered.
// view::pick's own rules are test_pick.cpp's; these follow a position from
// the map's pixels to a selection.

#include <QObject>
#include <QPointF>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <numbers>
#include <optional>

#include "map_pointer_rig.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/map_view.hpp"
#include "mov/test/must.hpp"
#include "mov/view/mark_ref.hpp"

namespace {

using mov::test::app::buoy;
using mov::test::app::Coops;
using mov::test::app::Ndbc;
using mov::test::app::pensacola;
using mov::test::app::PointerRig;
using mov::test::app::ref;
using ST = mov::core::StationType;

/// `dx`, `dy` px from `at`.
QPointF beside(mov::core::Location at, double dx, double dy = 0) {
  return PointerRig::pixel_of(at) + QPointF{dx, dy};
}

}  // namespace

TEST_CASE("a tap selects the station under it", "[app][pointer]") {
  PointerRig rig;
  rig.show();
  int changes = 0;
  QObject::connect(&rig.selection, &mov::app::Selection::changed,
                   &rig.selection, [&] { ++changes; });
  // Each tap on a station says so, once it is selected.
  int taps = 0;
  QObject::connect(&rig.pointer, &mov::app::MapPointer::stationTapped,
                   &rig.pointer, [&] {
                     ++taps;
                     CHECK(rig.selection.active());
                   });

  // On the buoy's far side, outside the gauge's disc: the buoy.
  rig.pointer.tapAt(beside(buoy, 3));
  CHECK(rig.selection.station() == ref<Ndbc>("PNSB1"));
  // On the buoy's centre, inside both discs: CO-OPS gauges are drawn on
  // top, and the top layer wins.
  rig.pointer.tapAt(beside(buoy, 0));
  CHECK(rig.selection.station() == ref<Coops>("8729840"));
  CHECK(changes == 2);

  // Outside every disc but within the 8 px tolerance: the nearest.
  rig.pointer.tapAt(beside(pensacola, -7));
  CHECK(rig.selection.station() == ref<Coops>("8729840"));
  CHECK(changes == 2);
  CHECK(taps == 3);

  CHECK(taps == 3);
}

// Decision 145: a click off the stations closes Details, as its Close does.
TEST_CASE("a tap on empty map clears the selection", "[app][pointer]") {
  PointerRig rig;
  rig.show();
  int changes = 0;
  QObject::connect(&rig.selection, &mov::app::Selection::changed,
                   &rig.selection, [&] { ++changes; });
  int taps = 0;
  QObject::connect(&rig.pointer, &mov::app::MapPointer::stationTapped,
                   &rig.pointer, [&] { ++taps; });
  rig.pointer.tapAt(beside(buoy, 3));
  REQUIRE(rig.selection.station() == ref<Ndbc>("PNSB1"));

  // Just past the 8 px tolerance of the gauge's disc.
  rig.pointer.tapAt(beside(pensacola, -12));
  CHECK_FALSE(rig.selection.active());
  CHECK(changes == 2);
  // Nothing selected: nothing changes.
  rig.pointer.tapAt({1, 1});
  CHECK(changes == 2);
  CHECK(taps == 1);
}

TEST_CASE("a tap on empty map whose press closed a popup keeps the selection",
          "[app][pointer]") {
  using enum mov::app::MapPointer::Press;
  PointerRig rig;
  rig.show();
  rig.pointer.tapAt(beside(buoy, 3));
  REQUIRE(rig.selection.station() == ref<Ndbc>("PNSB1"));

  rig.pointer.tapAt(beside(pensacola, -12), Qt::NoModifier, ClosedPopup);
  CHECK(rig.selection.station() == ref<Ndbc>("PNSB1"));
  // On a station such a tap selects all the same.
  rig.pointer.tapAt(beside(buoy, 0), Qt::NoModifier, ClosedPopup);
  CHECK(rig.selection.station() == ref<Coops>("8729840"));
  rig.pointer.tapAt(beside(pensacola, -12), Qt::NoModifier, Plain);
  CHECK_FALSE(rig.selection.active());
}

TEST_CASE("a tap with Shift on empty map changes nothing", "[app][pointer]") {
  PointerRig rig;
  rig.show();
  rig.pointer.tapAt(beside(buoy, 3), Qt::ShiftModifier);
  rig.pointer.tapAt(beside(pensacola, 0));
  REQUIRE(rig.selection.station() == ref<Coops>("8729840"));
  REQUIRE(rig.compared.slot_of(ref<Ndbc>("PNSB1")).has_value());

  rig.pointer.tapAt(beside(pensacola, -12), Qt::ShiftModifier);
  CHECK(rig.selection.station() == ref<Coops>("8729840"));
  CHECK(rig.compared.slot_of(ref<Ndbc>("PNSB1")).has_value());
  // Without Shift the comparison stays as it is too.
  rig.pointer.tapAt(beside(pensacola, -12));
  CHECK_FALSE(rig.selection.active());
  CHECK(rig.compared.slot_of(ref<Ndbc>("PNSB1")).has_value());
}

TEST_CASE("a tap with Shift compares the station, and selects nothing",
          "[app][pointer]") {
  PointerRig rig;
  rig.show();
  int taps = 0;
  QObject::connect(&rig.pointer, &mov::app::MapPointer::stationTapped,
                   &rig.pointer, [&] { ++taps; });
  const int shift = Qt::ShiftModifier;
  rig.pointer.tapAt(beside(buoy, 3), shift);
  CHECK(rig.compared.slot_of(ref<Ndbc>("PNSB1")).has_value());
  // Beside another key too: what counts is Shift.
  rig.pointer.tapAt(beside(pensacola, -4), shift | int{Qt::ControlModifier});
  CHECK(rig.compared.slot_of(ref<Coops>("8729840")).has_value());
  // Once more takes it out.
  rig.pointer.tapAt(beside(buoy, 3), shift);
  CHECK_FALSE(rig.compared.slot_of(ref<Ndbc>("PNSB1")).has_value());
  rig.pointer.tapAt({1, 1}, shift);
  CHECK_FALSE(rig.selection.active());
  CHECK(taps == 0);
  // Any other key leaves a tap what it is.
  rig.pointer.tapAt(beside(buoy, 3), Qt::ControlModifier);
  CHECK(rig.selection.station() == ref<Ndbc>("PNSB1"));
}

TEST_CASE("a tap picks only among the shown types", "[app][pointer]") {
  PointerRig rig;
  rig.show();
  // Pensacola's types hidden: its marker is not drawn, so the buoy is hit.
  rig.layers.set_shown(
      rig.layers.shown() -
      mov::core::TypeSet{ST::coops_water_level, ST::coops_met});
  rig.pointer.tapAt(beside(buoy, 0));
  CHECK(rig.selection.station() == ref<Ndbc>("PNSB1"));
  rig.pointer.tapAt(beside(pensacola, -3));
  CHECK(rig.selection.station() == ref<Ndbc>("PNSB1"));
}

// docs/chart-design.md §7.3: view::pick_letter's own rules are
// test_compare_mark.cpp's.
TEST_CASE("a compared station's letter is a target for its station",
          "[app][pointer][compare]") {
  PointerRig rig;
  rig.show();
  // Style zoom 8: the letter's centre is 14 px from the station.
  const double out = 14 / std::numbers::sqrt2;
  const QPointF gauge_letter = beside(pensacola, out, -out);
  rig.pointer.tapAt(gauge_letter);
  CHECK_FALSE(rig.selection.active());  // no member yet

  rig.pointer.hoverAt(gauge_letter);
  CHECK_FALSE(rig.pointer.overStation());
  rig.compared.add(ref<Coops>("8729840"));
  CHECK(mov::view::selected_station(rig.pointer.hovered()) ==
        ref<Coops>("8729840"));
  rig.pointer.tapAt(gauge_letter);
  CHECK(rig.selection.station() == ref<Coops>("8729840"));

  // The letter on another station's marker: the letter's station is meant.
  rig.layers.install<
      Ndbc>(mov::test::app::layer_of<
            Ndbc>(mov::test::app::catalog_of<Ndbc>(mov::test::app::catalog_text(
      "ndbc",
      R"({"id":"PNSB1","name":"Pensacola buoy","lon":-87.1838,"lat":30.4279,"ndbc":{"platform_type":"buoy"}})"))));
  const QPointF off =
      PointerRig::pixel_of(mov::test::location(30.4279, -87.1838)) -
      gauge_letter;
  REQUIRE(std::hypot(off.x(), off.y()) < 1);
  rig.selection.clear();
  rig.pointer.tapAt(gauge_letter);
  CHECK(rig.selection.station() == ref<Coops>("8729840"));

  // Out of the set, its letter is gone: the marker is under the pointer.
  const auto slot =
      mov::test::must(rig.compared.slot_of(ref<Coops>("8729840")));
  rig.compared.remove(mov::test::must(rig.compared.members()[slot.index()]).id);
  CHECK(mov::view::selected_station(rig.pointer.hovered()) ==
        ref<Ndbc>("PNSB1"));
  rig.pointer.tapAt(gauge_letter);
  CHECK(rig.selection.station() == ref<Ndbc>("PNSB1"));
}

TEST_CASE("where two letters overlap, the highlighted member's is meant",
          "[app][pointer][compare]") {
  PointerRig rig;
  rig.show();
  rig.compared.add(ref<Coops>("8729840"));
  rig.compared.add(ref<Ndbc>("PNSB1"));
  // The stations are 4.5 px apart, so are their letters.
  const double out = 14 / std::numbers::sqrt2;
  rig.pointer.hoverAt(beside(pensacola, out + 1.5, -out));
  CHECK(mov::view::selected_station(rig.pointer.hovered()) ==
        ref<Ndbc>("PNSB1"));  // the later one's

  const auto gauge =
      mov::test::must(rig.compared.slot_of(ref<Coops>("8729840")));
  rig.compared.highlight(
      mov::test::must(rig.compared.members()[gauge.index()]).id);
  CHECK(mov::view::selected_station(rig.pointer.hovered()) ==
        ref<Coops>("8729840"));
  rig.pointer.tapAt(beside(pensacola, out + 1.5, -out));
  CHECK(rig.selection.station() == ref<Coops>("8729840"));

  rig.compared.highlight(std::nullopt);
  CHECK(mov::view::selected_station(rig.pointer.hovered()) ==
        ref<Ndbc>("PNSB1"));
}

TEST_CASE("before the map reports a view, the pointer picks nothing",
          "[app][pointer]") {
  PointerRig rig;
  rig.pointer.tapAt(PointerRig::pixel_of(pensacola));
  rig.pointer.hoverAt(PointerRig::pixel_of(pensacola));
  CHECK(not rig.selection.active());
  CHECK(not rig.pointer.overStation());
}

TEST_CASE("a hover makes the station under the pointer hovered",
          "[app][pointer]") {
  PointerRig rig;
  rig.show();
  int changes = 0;
  QObject::connect(&rig.pointer, &mov::app::MapPointer::hoveredChanged,
                   &rig.pointer, [&] { ++changes; });

  rig.pointer.hoverAt(beside(buoy, 3));
  CHECK(mov::view::selected_station(rig.pointer.hovered()) ==
        ref<Ndbc>("PNSB1"));
  CHECK(rig.pointer.overStation());
  CHECK(changes == 1);
  rig.pointer.hoverAt(beside(buoy, 4));  // the same station: no change
  CHECK(changes == 1);
  rig.pointer.hoverAt(beside(buoy, 0));  // the overlap: the gauge on top
  CHECK(mov::view::selected_station(rig.pointer.hovered()) ==
        ref<Coops>("8729840"));
  CHECK(changes == 2);

  rig.pointer.hoverAt(beside(pensacola, -12));  // empty map
  CHECK(not rig.pointer.hovered());
  CHECK(not rig.pointer.overStation());
  CHECK(changes == 3);

  rig.pointer.hoverAt(beside(pensacola, 0));
  rig.pointer.hoverExited();
  CHECK(not rig.pointer.hovered());
  CHECK(changes == 5);
  // Hovering selects nothing.
  CHECK(not rig.selection.active());
}

TEST_CASE("the hover is picked again when the map changes under the pointer",
          "[app][pointer]") {
  PointerRig rig;
  rig.show();
  rig.pointer.hoverAt(beside(buoy, 3));
  REQUIRE(mov::view::selected_station(rig.pointer.hovered()) ==
          ref<Ndbc>("PNSB1"));

  // The buoy's type hidden: its marker is gone from under the pointer,
  // which is now 7.5 px from Pensacola's gauge, within the tolerance.
  const mov::core::TypeSet shown = rig.layers.shown();
  rig.layers.set_shown(shown - mov::core::TypeSet{ST::ndbc_buoy});
  CHECK(mov::view::selected_station(rig.pointer.hovered()) ==
        ref<Coops>("8729840"));
  rig.layers.set_shown(shown);
  CHECK(mov::view::selected_station(rig.pointer.hovered()) ==
        ref<Ndbc>("PNSB1"));

  // The map pans 40 px under the still pointer: once it settles, nothing
  // is under it. Before, the hover is the last pick's.
  mov::test::MapView moved = mov::test::app::gulf_view;
  moved.centre =
      mov::test::location(30.4044, -87.2112 + (40 * 360.0 / 131072.0));
  rig.camera.setView(moved.box());
  CHECK(mov::view::selected_station(rig.pointer.hovered()) ==
        ref<Ndbc>("PNSB1"));
  rig.time.advance(mov::app::MapCamera::settle_delay);
  CHECK(not rig.pointer.hovered());

  // After the pointer left the map, nothing is picked again.
  rig.pointer.hoverExited();
  rig.camera.setView(mov::test::app::gulf_view.box());
  rig.time.advance(mov::app::MapCamera::settle_delay);
  CHECK(not rig.pointer.hovered());
}
