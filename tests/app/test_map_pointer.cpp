// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapPointer (docs/gui-design.md §4.1, §5.3, §5.5): a tap selects the
// station under the pointer, the top layer's where markers overlap, and
// keeps the selection on empty map; a hover makes the station hovered.
// view::pick's own rules are test_pick.cpp's; these follow a position from
// the map's pixels to a selection.

#include <QObject>
#include <QPointF>
#include <catch2/catch_test_macros.hpp>

#include "map_pointer_rig.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/test/map_view.hpp"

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
  CHECK(rig.selection.current() == ref<Ndbc>("PNSB1"));
  // On the buoy's centre, inside both discs: CO-OPS gauges are drawn on
  // top, and the top layer wins.
  rig.pointer.tapAt(beside(buoy, 0));
  CHECK(rig.selection.current() == ref<Coops>("8729840"));
  CHECK(changes == 2);

  // Outside every disc but within the 8 px tolerance: the nearest.
  rig.pointer.tapAt(beside(pensacola, -7));
  CHECK(rig.selection.current() == ref<Coops>("8729840"));
  CHECK(changes == 2);
  CHECK(taps == 3);

  // Empty map keeps the selection.
  rig.pointer.tapAt(beside(pensacola, -12));
  rig.pointer.tapAt({1, 1});
  CHECK(rig.selection.current() == ref<Coops>("8729840"));
  CHECK(changes == 2);
  CHECK(taps == 3);
}

TEST_CASE("a tap picks only among the shown types", "[app][pointer]") {
  PointerRig rig;
  rig.show();
  // Pensacola's types hidden: its marker is not drawn, so the buoy is hit.
  rig.layers.set_shown(
      rig.layers.shown() -
      mov::core::TypeSet{ST::coops_water_level, ST::coops_met});
  rig.pointer.tapAt(beside(buoy, 0));
  CHECK(rig.selection.current() == ref<Ndbc>("PNSB1"));
  rig.pointer.tapAt(beside(pensacola, -4));
  CHECK(rig.selection.current() == ref<Ndbc>("PNSB1"));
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
  CHECK(rig.pointer.hovered() == ref<Ndbc>("PNSB1"));
  CHECK(rig.pointer.overStation());
  CHECK(changes == 1);
  rig.pointer.hoverAt(beside(buoy, 4));  // the same station: no change
  CHECK(changes == 1);
  rig.pointer.hoverAt(beside(buoy, 0));  // the overlap: the gauge on top
  CHECK(rig.pointer.hovered() == ref<Coops>("8729840"));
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
  REQUIRE(rig.pointer.hovered() == ref<Ndbc>("PNSB1"));

  // The buoy's type hidden: its marker is gone from under the pointer,
  // which is now 6 px from Pensacola's gauge, within the tolerance.
  const mov::core::TypeSet shown = rig.layers.shown();
  rig.layers.set_shown(shown - mov::core::TypeSet{ST::ndbc_buoy});
  CHECK(rig.pointer.hovered() == ref<Coops>("8729840"));
  rig.layers.set_shown(shown);
  CHECK(rig.pointer.hovered() == ref<Ndbc>("PNSB1"));

  // The map pans 40 px under the still pointer: once it settles, nothing
  // is under it. Before, the hover is the last pick's.
  mov::test::MapView moved = mov::test::app::gulf_view;
  moved.centre =
      mov::test::location(30.4044, -87.2112 + (40 * 360.0 / 131072.0));
  rig.camera.setView(moved.box());
  CHECK(rig.pointer.hovered() == ref<Ndbc>("PNSB1"));
  rig.time.advance(mov::app::MapCamera::settle_delay);
  CHECK(not rig.pointer.hovered());

  // After the pointer left the map, nothing is picked again.
  rig.pointer.hoverExited();
  rig.camera.setView(mov::test::app::gulf_view.box());
  rig.time.advance(mov::app::MapCamera::settle_delay);
  CHECK(not rig.pointer.hovered());
}
