// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::pick (docs/gui-design.md section 5.3): hits inside the drawn disc,
// the tolerance, overlapping layers, ties, disabled types, the antimeridian,
// and the radius changing with the zoom.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/pick.hpp"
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
using view::MarkerKind;
using view::Pick;
using view::PickLayer;
using ST = core::StationType;

constexpr double zoom = 8.0;  // station radius 5 px, prediction 4 px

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
  return view::build_station_payload(*c);
}

/// The id of the station a pick found.
std::string picked_id(std::span<const PickLayer> layers,
                      const std::optional<Pick>& picked) {
  if (not picked) {
    FAIL("nothing picked");
    return {};
  }
  const Pick p = *picked;
  REQUIRE(p.layer < layers.size());
  const auto& ref = layers[p.layer].payload.get().refs()[p.feature];
  return std::visit(
      [](const auto& r) -> std::string {
        if constexpr (requires { r.id; }) {
          return std::string{r.id.value()};
        } else {
          return "project";
        }
      },
      ref);
}

const core::TypeSet buoys{ST::ndbc_buoy};
const core::TypeSet all_ndbc{ST::ndbc_buoy, ST::ndbc_fixed};

}  // namespace

TEST_CASE("pick finds nothing without layers or stations", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto pointer = screen.point(0, 0);
  CHECK(not view::pick({}, pointer, scale, view::pick_tolerance));
  const auto empty = payload({});
  const std::array layers{PickLayer{
      .payload = empty, .enabled = all_ndbc, .kind = MarkerKind::station}};
  CHECK(not view::pick(layers, pointer, scale, view::pick_tolerance));
}

TEST_CASE("pick hits a marker whose disc holds the pointer", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto p = payload({ndbc("41001", screen.location(3, 0)),
                          ndbc("41002", screen.location(40, 0))});
  const std::array layers{PickLayer{
      .payload = p, .enabled = all_ndbc, .kind = MarkerKind::station}};
  const auto found =
      view::pick(layers, screen.point(0, 0), scale, view::pick_tolerance);
  CHECK(found == Pick{.layer = 0, .feature = 0});
  CHECK(picked_id(layers, found) == "41001");
  CHECK(picked_id(layers, view::pick(layers, screen.point(38, 1), scale,
                                     view::pick_tolerance)) == "41002");
}

TEST_CASE("pick takes the nearest center within the tolerance",
          "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto p = payload({ndbc("41001", screen.location(7, 0))});
  const std::array layers{PickLayer{
      .payload = p, .enabled = all_ndbc, .kind = MarkerKind::station}};
  // 7 px: outside the 5 px disc, inside the 8 px tolerance.
  CHECK(picked_id(layers, view::pick(layers, screen.point(0, 0), scale,
                                     view::pick_tolerance)) == "41001");
  // 9 px: outside both.
  CHECK(
      not view::pick(layers, screen.point(-2, 0), scale, view::pick_tolerance));
  // A smaller tolerance than the disc still hits inside the disc.
  CHECK(view::pick(layers, screen.point(3, 0), scale, px(1)));
  CHECK(not view::pick(layers, screen.point(0, 0), scale, px(1)));
}

TEST_CASE("pick: the topmost layer with a hit wins", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto top = payload({ndbc("41001", screen.location(4, 0))});
  const auto bottom = payload({ndbc("41002", screen.location(1, 0))});
  const std::array layers{
      PickLayer{
          .payload = top, .enabled = all_ndbc, .kind = MarkerKind::station},
      PickLayer{
          .payload = bottom, .enabled = all_ndbc, .kind = MarkerKind::station}};
  // Both discs hold the pointer; the bottom center is nearer, the top wins.
  CHECK(view::pick(layers, screen.point(0, 0), scale, view::pick_tolerance) ==
        Pick{.layer = 0, .feature = 0});
}

TEST_CASE("pick: within a layer the nearest center wins", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto p = payload({ndbc("41001", screen.location(4, 0)),
                          ndbc("41002", screen.location(0, 2)),
                          ndbc("41003", screen.location(-3, -3))});
  const std::array layers{PickLayer{
      .payload = p, .enabled = all_ndbc, .kind = MarkerKind::station}};
  CHECK(picked_id(layers, view::pick(layers, screen.point(0, 0), scale,
                                     view::pick_tolerance)) == "41002");
}

TEST_CASE("pick: the marker kind sets the disc", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  // A prediction marker is 4 px at zoom 8, a station marker 5 px.
  const auto top = payload({ndbc("41001", screen.location(4.5, 0))});
  const auto bottom = payload({ndbc("41002", screen.location(-4.8, 0))});
  const std::array layers{
      PickLayer{
          .payload = top, .enabled = all_ndbc, .kind = MarkerKind::prediction},
      PickLayer{
          .payload = bottom, .enabled = all_ndbc, .kind = MarkerKind::station}};
  // The top center is nearer but its disc misses: the bottom hit wins.
  CHECK(view::pick(layers, screen.point(0, 0), scale, view::pick_tolerance) ==
        Pick{.layer = 1, .feature = 0});
  // Drawn as a station, the top disc holds the pointer too, and wins.
  const std::array as_stations{
      PickLayer{
          .payload = top, .enabled = all_ndbc, .kind = MarkerKind::station},
      layers[1]};
  CHECK(view::pick(as_stations, screen.point(0, 0), scale,
                   view::pick_tolerance) == Pick{.layer = 0, .feature = 0});
}

TEST_CASE("pick: the disc grows with the zoom", "[view][pick]") {
  // 8.5 px from the center: inside the 9 px disc at zoom 16, outside both
  // the 5 px disc and the 8 px tolerance at zoom 8.
  for (const double z : {8.0, 16.0}) {
    const auto scale = scale_at(z);
    const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
    const auto p = payload({ndbc("41001", screen.location(0, 8.5))});
    const std::array layers{PickLayer{
        .payload = p, .enabled = all_ndbc, .kind = MarkerKind::station}};
    const auto found =
        view::pick(layers, screen.point(0, 0), scale, view::pick_tolerance);
    CHECK(found.has_value() == (z == 16.0));
  }
}

TEST_CASE("pick ties", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto at = screen.location(6, 0);  // outside the disc, in tolerance

  SECTION("within a layer, the lower feature") {
    const auto p = payload({ndbc("41001", at), ndbc("41002", at)});
    const std::array layers{PickLayer{
        .payload = p, .enabled = all_ndbc, .kind = MarkerKind::station}};
    CHECK(view::pick(layers, screen.point(0, 0), scale, view::pick_tolerance) ==
          Pick{.layer = 0, .feature = 0});
    // In the disc too.
    CHECK(view::pick(layers, screen.point(5, 0), scale, view::pick_tolerance) ==
          Pick{.layer = 0, .feature = 0});
  }
  SECTION("by the tolerance, the higher layer") {
    const auto top = payload({ndbc("41001", at)});
    const auto bottom = payload({ndbc("41002", at)});
    const std::array layers{
        PickLayer{
            .payload = top, .enabled = all_ndbc, .kind = MarkerKind::station},
        PickLayer{.payload = bottom,
                  .enabled = all_ndbc,
                  .kind = MarkerKind::station}};
    CHECK(view::pick(layers, screen.point(0, 0), scale, view::pick_tolerance) ==
          Pick{.layer = 0, .feature = 0});
  }
  SECTION("by the tolerance, a nearer center in a lower layer") {
    const auto top = payload({ndbc("41001", at)});
    const auto bottom = payload({ndbc("41002", screen.location(-5.5, 0))});
    const std::array layers{
        PickLayer{
            .payload = top, .enabled = all_ndbc, .kind = MarkerKind::station},
        PickLayer{.payload = bottom,
                  .enabled = all_ndbc,
                  .kind = MarkerKind::station}};
    CHECK(view::pick(layers, screen.point(0, 0), scale, view::pick_tolerance) ==
          Pick{.layer = 1, .feature = 0});
  }
}

TEST_CASE("pick skips disabled types", "[view][pick]") {
  const auto scale = scale_at(zoom);
  const Screen screen{mov::test::view::mercator(0.25, 0.4), scale};
  const auto p = payload({ndbc("BURL1", screen.location(1, 0), "fixed"),
                          ndbc("41001", screen.location(6, 0), "buoy")});
  const std::array buoys_only{
      PickLayer{.payload = p, .enabled = buoys, .kind = MarkerKind::station}};
  // The fixed station under the pointer is hidden: the buoy in tolerance.
  CHECK(picked_id(buoys_only, view::pick(buoys_only, screen.point(0, 0), scale,
                                         view::pick_tolerance)) == "41001");
  const std::array both{PickLayer{
      .payload = p, .enabled = all_ndbc, .kind = MarkerKind::station}};
  CHECK(picked_id(both, view::pick(both, screen.point(0, 0), scale,
                                   view::pick_tolerance)) == "BURL1");
  const std::array none{PickLayer{
      .payload = p, .enabled = core::TypeSet{}, .kind = MarkerKind::station}};
  CHECK(not view::pick(none, screen.point(0, 0), scale, view::pick_tolerance));
  // Another provider's types show nothing of this payload.
  const std::array other{PickLayer{.payload = p,
                                   .enabled = core::TypeSet{ST::usgs_stream},
                                   .kind = MarkerKind::station}};
  CHECK(not view::pick(other, screen.point(0, 0), scale, view::pick_tolerance));
}

TEST_CASE("pick across the antimeridian", "[view][pick]") {
  const auto scale = scale_at(zoom);
  // The origin just east of x = 0: 3 px west of it is just west of x = 1.
  const Screen screen{mov::test::view::mercator(1e-6, 0.4), scale};
  const auto west = screen.point(-3, 0);
  REQUIRE(west.x() > 0.99);
  const auto p = payload({ndbc("51001", core::from_mercator(west))});
  const std::array layers{PickLayer{
      .payload = p, .enabled = all_ndbc, .kind = MarkerKind::station}};
  CHECK(view::pick(layers, screen.point(0, 0), scale, view::pick_tolerance) ==
        Pick{.layer = 0, .feature = 0});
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
  const auto p = view::build_station_payload(*c);
  // Draw order, topmost first: gauges above predictions.
  const std::array layers{
      PickLayer{.payload = p,
                .enabled = core::TypeSet{ST::coops_water_level},
                .kind = MarkerKind::station},
      PickLayer{.payload = p,
                .enabled = core::TypeSet{ST::coops_predictions},
                .kind = MarkerKind::prediction}};
  // Both discs hold the pointer: the gauge layer is on top.
  CHECK(picked_id(layers, view::pick(layers, screen.point(0, 0), scale,
                                     view::pick_tolerance)) == "8720002");
  // With the predictions off, the prediction station is not there.
  const std::array gauges_only{layers[0]};
  CHECK(picked_id(gauges_only, view::pick(gauges_only, screen.point(3, 0),
                                          scale, view::pick_tolerance)) ==
        "8720002");
  // With the gauges off, only the prediction station is.
  const std::array predictions_only{layers[1]};
  CHECK(picked_id(predictions_only,
                  view::pick(predictions_only, screen.point(-1, 0), scale,
                             view::pick_tolerance)) == "8720001");
}
