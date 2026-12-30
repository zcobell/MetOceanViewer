// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::pick (docs/gui-design.md section 5.3): hits inside the drawn disc,
// the tolerance, the stacking order of the layer table, project layers in
// list order, ties, shown types, the antimeridian, and the radius changing
// with the zoom.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/must.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/nested_rings.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/station_ref.hpp"
#include "view_test_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using mov::test::view::Coops;
using mov::test::view::Ndbc;
using mov::test::view::px;
using mov::test::view::scale_at;
using mov::test::view::Screen;
using view::CatalogLayer;
using view::CatalogPickLayer;
using view::PickLayer;
using view::ProjectPickLayer;
using ST = core::StationType;

// Radii at zoom 8: gauge 5 px, prediction 4 px, project 5.5 px.
constexpr double zoom = 8.0;

core::StationText text(std::string_view s) {
  auto t = core::StationText::make(std::string{s});
  REQUIRE(t.has_value());
  return *std::move(t);
}

template <class P>
core::StationId<P> id_of(std::string_view raw) {
  auto id = core::StationId<P>::make(raw);
  REQUIRE(id.has_value());
  return *std::move(id);
}

/// An NDBC station: a buoy, or with platform "fixed" a fixed station.
io::CatalogEntry<Ndbc> ndbc(std::string_view id, core::Location at,
                            std::string_view platform = "buoy") {
  return {.station = {.id = id_of<Ndbc>(id),
                      .name = text(id),
                      .location = at,
                      .validity = {}},
          .caps = {.owner = text(""),
                   .program = text(""),
                   .platform_type = text(platform),
                   .elevation = std::nullopt}};
}

view::StationPayload payload(std::vector<io::CatalogEntry<Ndbc>> entries) {
  auto c = io::NdbcCatalog::make({.generated = {}, .sources = {}},
                                 std::move(entries));
  REQUIRE(c.has_value());
  return view::build_station_payload(*c).payload;
}

/// What a pick found: a catalog id, "project <layer>/<station>", or
/// "mark <layer>/<mark>".
std::string name_of(const std::optional<view::Selected>& picked) {
  if (not picked) {
    return "nothing";
  }
  if (const auto mark = view::selected_mark(picked)) {
    return "mark " + std::to_string(mark->layer.value()) + "/" +
           std::to_string(mark->mark);
  }
  const view::StationRef found =
      mov::test::must(view::selected_station(picked));
  return std::visit(
      core::Overloaded{[](const view::ProjectStationRef& r) {
                         return "project " + std::to_string(r.layer.value()) +
                                "/" + std::to_string(r.station);
                       },
                       [](const auto& r) { return std::string{r.id.value()}; }},
      found);
}

view::ProjectPayload project(std::uint32_t layer,
                             std::vector<core::Location> stations) {
  return view::build_project_payload(view::LayerId{layer}, stations);
}

const core::TypeSet buoys{ST::ndbc_buoy};
const core::TypeSet all_ndbc{ST::ndbc_buoy, ST::ndbc_fixed};

PickLayer ndbc_layer(const view::StationPayload& p,
                     core::TypeSet shown = all_ndbc) {
  return CatalogPickLayer{
      .payload = p, .shown = shown, .layer = CatalogLayer::ndbc};
}

PickLayer project_layer(const view::ProjectPayload& p) {
  return ProjectPickLayer{.payload = p};
}

}  // namespace

TEST_CASE("pick finds nothing without layers or stations", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto pointer = screen.point(0, 0);
  CHECK(not view::pick({}, pointer, scale, view::pick_tolerance));
  const auto empty = payload({});
  const auto no_project = project(1, {});
  const std::array layers{ndbc_layer(empty), project_layer(no_project)};
  CHECK(not view::pick(layers, pointer, scale, view::pick_tolerance));
}

TEST_CASE("pick hits a marker whose disc holds the pointer", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto p = payload({ndbc("41001", screen.location(3, 0)),
                          ndbc("41002", screen.location(40, 0))});
  const std::array layers{ndbc_layer(p)};
  const auto found =
      view::pick(layers, screen.point(0, 0), scale, view::pick_tolerance);
  CHECK(view::selected_station(found) ==
        view::StationRef{view::CatalogRef<Ndbc>{.id = id_of<Ndbc>("41001")}});
  CHECK(name_of(view::pick(layers, screen.point(38, 1), scale,
                           view::pick_tolerance)) == "41002");
}

TEST_CASE("pick takes the nearest center within the tolerance",
          "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto p = payload({ndbc("41001", screen.location(7, 0))});
  const std::array layers{ndbc_layer(p)};
  // 7 px: outside the 5 px disc, inside the 8 px tolerance.
  CHECK(name_of(view::pick(layers, screen.point(0, 0), scale,
                           view::pick_tolerance)) == "41001");
  // 9 px: outside both.
  CHECK(
      not view::pick(layers, screen.point(-2, 0), scale, view::pick_tolerance));
  // A smaller tolerance than the disc still hits inside the disc.
  CHECK(view::pick(layers, screen.point(3, 0), scale, px(1)));
  CHECK(not view::pick(layers, screen.point(0, 0), scale, px(1)));
}

TEST_CASE("pick: the higher layer of the table with a hit wins",
          "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto buoys_payload = payload({ndbc("41001", screen.location(4, 0))});
  const auto files = project(1, {screen.location(1, 0)});
  // Both discs hold the pointer and the buoy's center is nearer, but
  // project stations are drawn above the catalogs (decision 108): the
  // project station wins, whatever the list order.
  const std::array layers{ndbc_layer(buoys_payload), project_layer(files)};
  CHECK(name_of(view::pick(layers, screen.point(3, 0), scale,
                           view::pick_tolerance)) == "project 1/0");
}

TEST_CASE("pick: project layers stack in the order given", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto first = project(1, {screen.location(4, 0)});
  const auto second = project(2, {screen.location(1, 0)});
  const std::array layers{project_layer(first), project_layer(second)};
  CHECK(view::selected_station(view::pick(layers, screen.point(0, 0), scale,
                                          view::pick_tolerance)) ==
        view::StationRef{
            view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0}});
  const std::array swapped{project_layer(second), project_layer(first)};
  CHECK(name_of(view::pick(swapped, screen.point(0, 0), scale,
                           view::pick_tolerance)) == "project 2/0");
}

TEST_CASE("pick: within a layer the nearest center wins", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto p = payload({ndbc("41001", screen.location(4, 0)),
                          ndbc("41002", screen.location(0, 2)),
                          ndbc("41003", screen.location(-3, -3))});
  const std::array layers{ndbc_layer(p)};
  CHECK(name_of(view::pick(layers, screen.point(0, 0), scale,
                           view::pick_tolerance)) == "41002");
  const auto files = project(3, {screen.location(4, 0), screen.location(0, 2),
                                 screen.location(-3, -3)});
  const std::array projects{project_layer(files)};
  CHECK(name_of(view::pick(projects, screen.point(0, 0), scale,
                           view::pick_tolerance)) == "project 3/1");
}

TEST_CASE("pick: the marker sets the disc", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  core::Capabilities<Coops> harmonic{};
  harmonic.predictions = core::coops::Predictions::any_interval;
  auto c =
      io::CoopsCatalog::make({.generated = {}, .sources = {}},
                             {{.station = {.id = id_of<Coops>("8720001"),
                                           .name = text("8720001"),
                                           .location = screen.location(4.5, 0),
                                           .validity = {}},
                               .caps = harmonic}});
  REQUIRE(c.has_value());
  const auto coops = view::build_station_payload(*c).payload;
  const auto files = project(1, {screen.location(-3, 0)});
  const std::array layers{
      PickLayer{CatalogPickLayer{.payload = coops,
                                 .shown = core::TypeSet{ST::coops_predictions},
                                 .layer = CatalogLayer::coops_predictions}},
      project_layer(files)};
  // The project ring (5.5 px) is drawn above the prediction ring (4 px):
  // where both discs hold the pointer (3.5 px from the prediction, 4 px
  // from the project station), the project station wins.
  CHECK(name_of(view::pick(layers, screen.point(1, 0), scale,
                           view::pick_tolerance)) == "project 1/0");
  // Where only the prediction's disc holds it (0.5 px; 7 px from the
  // project station), the prediction wins.
  CHECK(name_of(view::pick(layers, screen.point(4, 0), scale,
                           view::pick_tolerance)) == "8720001");
}

TEST_CASE("pick: the disc grows with the zoom", "[view][pick]") {
  // 8.5 px from the center: inside the 12 px disc at zoom 16, outside both
  // the 5 px disc and the 8 px tolerance at zoom 8.
  for (const double z : {8.0, 16.0}) {
    const auto scale = scale_at(z);
    const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
    const auto p = payload({ndbc("41001", screen.location(0, 8.5))});
    const std::array layers{ndbc_layer(p)};
    const auto found =
        view::pick(layers, screen.point(0, 0), scale, view::pick_tolerance);
    CHECK(found.has_value() == (z == 16.0));
  }
}

TEST_CASE("pick ties", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  // Outside the gauge disc (5 px) and the project disc (5.5 px), within
  // the tolerance.
  const auto at = screen.location(6, 0);

  SECTION("within a layer, the lower position in the payload") {
    const auto p = payload({ndbc("41001", at), ndbc("41002", at)});
    const std::array layers{ndbc_layer(p)};
    CHECK(name_of(view::pick(layers, screen.point(0, 0), scale,
                             view::pick_tolerance)) == "41001");
    // In the disc too.
    CHECK(name_of(view::pick(layers, screen.point(5, 0), scale,
                             view::pick_tolerance)) == "41001");
  }
  SECTION("by the tolerance, the higher layer") {
    const auto p = payload({ndbc("41001", at)});
    const auto files = project(1, {at});
    // The project layers are drawn over the catalogs (decision 108).
    const std::array layers{ndbc_layer(p), project_layer(files)};
    CHECK(name_of(view::pick(layers, screen.point(0, 0), scale,
                             view::pick_tolerance)) == "project 1/0");
    const auto more = project(2, {at});
    const std::array projects{project_layer(more), project_layer(files)};
    CHECK(name_of(view::pick(projects, screen.point(0, 0), scale,
                             view::pick_tolerance)) == "project 2/0");
  }
  SECTION("by the tolerance, a nearer center in a lower layer") {
    const auto p = payload({ndbc("41001", screen.location(6, 0))});
    const auto files = project(1, {screen.location(-7, 0)});
    const std::array layers{ndbc_layer(p), project_layer(files)};
    CHECK(name_of(view::pick(layers, screen.point(0, 0), scale,
                             view::pick_tolerance)) == "41001");
  }
}

TEST_CASE("pick skips the types not shown", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto p = payload({ndbc("BURL1", screen.location(1, 0), "fixed"),
                          ndbc("41001", screen.location(6, 0), "buoy")});
  // The fixed station under the pointer is hidden: the buoy in tolerance.
  const std::array buoys_only{ndbc_layer(p, buoys)};
  CHECK(name_of(view::pick(buoys_only, screen.point(0, 0), scale,
                           view::pick_tolerance)) == "41001");
  const std::array both{ndbc_layer(p)};
  CHECK(name_of(view::pick(both, screen.point(0, 0), scale,
                           view::pick_tolerance)) == "BURL1");
  // The session's whole set shows what the layer may draw of it.
  const std::array session{ndbc_layer(
      p, core::TypeSet{ST::ndbc_buoy, ST::ndbc_fixed, ST::usgs_stream})};
  CHECK(name_of(view::pick(session, screen.point(0, 0), scale,
                           view::pick_tolerance)) == "BURL1");
  const std::array none{ndbc_layer(p, core::TypeSet{})};
  CHECK(not view::pick(none, screen.point(0, 0), scale, view::pick_tolerance));
  // Another provider's types show nothing of this payload.
  const std::array other{ndbc_layer(p, core::TypeSet{ST::usgs_stream})};
  CHECK(not view::pick(other, screen.point(0, 0), scale, view::pick_tolerance));
  // Nor does another layer: the USGS layer draws no NDBC type.
  const std::array wrong_layer{PickLayer{CatalogPickLayer{
      .payload = p, .shown = all_ndbc, .layer = CatalogLayer::usgs}}};
  CHECK(not view::pick(wrong_layer, screen.point(0, 0), scale,
                       view::pick_tolerance));
}

TEST_CASE("pick across the antimeridian", "[view][pick]") {
  const auto scale = scale_at(zoom);
  // The origin just east of x = 0: 3 px west of it is just west of x = 1.
  const Screen screen{mov::test::view::mercator(1e-6, 0.4), scale};
  const auto west = screen.point(-3, 0);
  REQUIRE(west.x() > 0.99);
  const auto p = payload({ndbc("51001", core::from_mercator(west))});
  const std::array layers{ndbc_layer(p)};
  CHECK(name_of(view::pick(layers, screen.point(0, 0), scale,
                           view::pick_tolerance)) == "51001");
}

TEST_CASE("pick over one CO-OPS payload drawn as two layers", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  core::Capabilities<Coops> gauge{};
  gauge.observed = core::coops::ObservedSet{core::coops::Observed::six_minute};
  core::Capabilities<Coops> harmonic{};
  harmonic.predictions = core::coops::Predictions::any_interval;
  const auto entry = [&](std::string_view id, double dx,
                         const core::Capabilities<Coops>& caps) {
    return io::CatalogEntry<Coops>{
        .station = {.id = id_of<Coops>(id),
                    .name = text(id),
                    .location = screen.location(dx, 0),
                    .validity = {}},
        .caps = caps};
  };
  auto c = io::CoopsCatalog::make(
      {.generated = {}, .sources = {}},
      {entry("8720001", 2, harmonic), entry("8720002", -3, gauge)});
  REQUIRE(c.has_value());
  const auto p = view::build_station_payload(*c).payload;
  const core::TypeSet shown{ST::coops_water_level, ST::coops_predictions};
  // Listed bottom first: pick stacks them by the table, gauges on top.
  const std::array layers{
      PickLayer{CatalogPickLayer{.payload = p,
                                 .shown = shown,
                                 .layer = CatalogLayer::coops_predictions}},
      PickLayer{CatalogPickLayer{
          .payload = p, .shown = shown, .layer = CatalogLayer::coops_gauges}}};
  // Both discs hold the pointer: the gauge layer is on top.
  CHECK(name_of(view::pick(layers, screen.point(0, 0), scale,
                           view::pick_tolerance)) == "8720002");
  // With the gauges off, only the prediction station is there.
  const std::array predictions_only{layers[0]};
  CHECK(name_of(view::pick(predictions_only, screen.point(-1, 0), scale,
                           view::pick_tolerance)) == "8720001");
  // With the predictions off, the prediction station is not there.
  const core::TypeSet gauges{ST::coops_water_level};
  const std::array gauges_only{
      PickLayer{CatalogPickLayer{.payload = p,
                                 .shown = gauges,
                                 .layer = CatalogLayer::coops_predictions}}};
  CHECK(not view::pick(gauges_only, screen.point(3, 0), scale,
                       view::pick_tolerance));
}

TEST_CASE("a click finds the nested ring it is on", "[view][pick]") {
  const auto scale = scale_at(8.0);  // the rings end at 5.5, 8.5 and 11.5 px
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const std::vector here{screen.location(0, 0)};
  const std::vector payloads{project(1, here), project(2, here),
                             project(3, here), project(4, here)};
  const auto rings = view::nest_rings(core::to_vector(
      payloads | std::views::transform([](const auto& p) { return &p; })));
  std::vector<PickLayer> layers;
  layers.reserve(payloads.size());
  // A loop: payloads and rings side by side.
  for (std::size_t i = 0; i < payloads.size(); ++i) {
    layers.emplace_back(
        ProjectPickLayer{.payload = payloads[i], .rings = rings[i]});
  }
  const auto picked = [&](double x) {
    return view::selected_station(
        view::pick(layers, screen.point(x, 0), scale, px(0)));
  };
  const auto station_of = [](std::uint32_t layer) {
    return view::StationRef{
        view::ProjectStationRef{.layer = view::LayerId{layer}, .station = 0}};
  };
  // The first of four layers is not drawn.
  CHECK(picked(0) == station_of(2));
  CHECK(picked(5) == station_of(2));
  CHECK(picked(7) == station_of(3));
  CHECK(picked(10) == station_of(4));
  CHECK(not picked(12).has_value());
  // A click on the nest leads to all four, the first too.
  CHECK(view::markers_here(layers, station_of(3), screen.point(0, 0), scale) ==
        std::vector{view::MarkerHere{.what = station_of(1), .layer = 0},
                    view::MarkerHere{.what = station_of(2), .layer = 1},
                    view::MarkerHere{.what = station_of(3), .layer = 2},
                    view::MarkerHere{.what = station_of(4), .layer = 3}});
}

TEST_CASE("a click in a wide ring wins over the center of a near one",
          "[view][pick]") {
  const auto scale = scale_at(8.0);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  // One layer: a station with the third ring, and one with the first beside.
  const auto payload =
      project(1, {screen.location(0, 0), screen.location(18, 0)});
  const view::LayerRings rings{
      {.step = view::RingStep::all[2], .widest = view::RingStep::all[2]}, {}};
  const std::vector<PickLayer> layers{
      ProjectPickLayer{.payload = payload, .rings = rings}};
  CHECK(view::selected_station(
            view::pick(layers, screen.point(11, 0), scale, px(8))) ==
        view::StationRef{
            view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0}});
}

namespace {

/// A mark `error` metres too high, or dry.
core::HighWaterMark mark_at(core::Location at, std::optional<double> error) {
  const auto metres = [](double v) {
    return core::Length::in(v, core::LengthUnit::meter);
  };
  return {.location = at,
          .ground = metres(0),
          .observed = metres(2),
          .modeled = error ? core::WetDry{core::Wet{metres(2 + *error)}}
                           : core::WetDry{core::Dry{}}};
}

/// A layer of marks as pick is given it.
struct Marks {
  Marks(std::uint32_t layer, const std::vector<core::HighWaterMark>& marks)
      : index{core::PointIndex::build(core::to_vector(
            marks | std::views::transform(&core::HighWaterMark::location)))},
        payload{view::hwm_payload(view::LayerId{layer}, marks,
                                  core::ErrorClasses::meters_default())} {}
  [[nodiscard]] PickLayer layer() const {
    return view::HwmPickLayer{.index = index, .payload = payload};
  }
  core::PointIndex index;
  view::HwmPayload payload;
};

}  // namespace

TEST_CASE("a mark's disc is as large as its class says",
          "[view][pick][marks]") {
  const auto scale = scale_at(zoom);  // 5 px in the middle, 8 px at the ends
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const Marks marks{
      7,
      {mark_at(screen.location(0, 0), 0.1), mark_at(screen.location(50, 0), 4),
       mark_at(screen.location(100, 0), std::nullopt)}};
  const std::array layers{marks.layer()};
  const auto at = [&](double x) {
    return name_of(view::pick(layers, screen.point(x, 0), scale, px(0)));
  };
  CHECK(at(4.9) == "mark 7/0");
  CHECK(at(5.1) == "nothing");
  CHECK(at(50 + 7.9) == "mark 7/1");
  CHECK(at(50 + 8.1) == "nothing");
  CHECK(at(100 + 4.9) == "mark 7/2");
  CHECK(at(100 + 5.1) == "nothing");
}

TEST_CASE("a hit on a large mark wins over a small one's near miss",
          "[view][pick][marks]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const Marks marks{7,
                    {mark_at(screen.location(13, 0), 0.1),
                     mark_at(screen.location(0, 0), 4)}};
  const std::array layers{marks.layer()};
  // 7 px from the large one's center and 6 px from the small one's.
  CHECK(name_of(view::pick(layers, screen.point(7, 0), scale,
                           view::pick_tolerance)) == "mark 7/1");
}

TEST_CASE("marks lie over the networks and under the project's stations",
          "[view][pick][marks]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto here = screen.location(0, 0);
  const auto buoy = payload({ndbc("41001", here)});
  const Marks marks{7, {mark_at(here, 0.1)}};
  const Marks later{8, {mark_at(here, 0.1)}};
  const auto files = project(1, {here});
  const auto picked = [&](std::vector<PickLayer> layers) {
    return name_of(
        view::pick(layers, screen.point(0, 0), scale, view::pick_tolerance));
  };
  CHECK(picked({ndbc_layer(buoy), marks.layer()}) == "mark 7/0");
  CHECK(picked({ndbc_layer(buoy), marks.layer(), project_layer(files)}) ==
        "project 1/0");
  // Among themselves in the order given.
  CHECK(picked({later.layer(), marks.layer()}) == "mark 8/0");
}

TEST_CASE("of marks at one place the first is picked, whatever their sizes",
          "[view][pick][marks]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto here = screen.location(0, 0);
  const auto picked = [&](double first, double second, double x) {
    const Marks marks{7, {mark_at(here, first), mark_at(here, second)}};
    const std::array layers{marks.layer()};
    return name_of(view::pick(layers, screen.point(x, 0), scale, px(0)));
  };
  CHECK(picked(0.1, 4, 0) == "mark 7/0");
  CHECK(picked(4, 0.1, 0) == "mark 7/0");
  // The larger second one is seen about the first, and picked there.
  CHECK(picked(0.1, 4, 6.5) == "mark 7/1");
  CHECK(picked(4, 0.1, 6.5) == "mark 7/0");
}

TEST_CASE("the marks here are listed with the stations",
          "[view][pick][marks]") {
  const auto scale = scale_at(zoom);  // 5 px in the middle, 8 px at the ends
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto here = screen.location(0, 0);
  const auto buoy = payload({ndbc("41001", here)});
  const auto files = project(1, {here});
  // Two at one point, a third 6 px off, and one that is not here.
  const Marks marks{
      7,
      {mark_at(here, 0.1), mark_at(here, 4), mark_at(screen.location(6, 0), 4),
       mark_at(screen.location(40, 0), 0.1)}};
  const std::vector<PickLayer> layers{marks.layer(), ndbc_layer(buoy),
                                      project_layer(files)};
  const auto mark = [](std::uint32_t n) {
    return view::Selected{view::HwmRef{.layer = view::LayerId{7}, .mark = n}};
  };
  const view::Selected station{view::StationRef{
      view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0}}};
  const view::Selected gauge{
      view::StationRef{view::CatalogRef<Ndbc>{.id = id_of<Ndbc>("41001")}}};
  const auto around = [&](const view::Selected& what, double x) {
    return view::markers_here(layers, what, screen.point(x, 0), scale);
  };
  // As they are drawn: the ring, the marks with the first on top, the buoy.
  // The third mark is here for the small one, whose disc it all but covers.
  CHECK(around(mark(0), 0) ==
        std::vector{view::MarkerHere{.what = station, .layer = 0},
                    view::MarkerHere{.what = mark(0), .layer = 1},
                    view::MarkerHere{.what = mark(1), .layer = 1},
                    view::MarkerHere{.what = mark(2), .layer = 1},
                    view::MarkerHere{.what = gauge, .layer = 2}});
  // The larger one is not: enough of each shows.
  CHECK_FALSE(std::ranges::contains(around(mark(1), 0), mark(2),
                                    &view::MarkerHere::what));
  for (const view::Selected& what : {station, gauge}) {
    const auto found = around(what, 0);
    CHECK(std::ranges::contains(found, mark(0), &view::MarkerHere::what));
    CHECK(std::ranges::contains(found, mark(1), &view::MarkerHere::what));
  }
  CHECK(around(mark(3), 40) ==
        std::vector{view::MarkerHere{.what = mark(3), .layer = 1}});
}
