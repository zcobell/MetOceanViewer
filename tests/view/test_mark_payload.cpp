// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// hwm_payload: a feature per mark with its layer and its class, which is
// core::classify's; the counts; the source of several layers; the decimals
// that the breaks are written with.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/units.hpp"
#include "mov/io/hwm_file.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/test/fixture.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/mark_payload.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using core::HwmCategory;

constexpr view::LayerId layer{7};

core::Length metres(double v) {
  return core::Length::in(v, core::LengthUnit::meter);
}

core::HighWaterMark mark(double lon, std::optional<double> error) {
  return {.location = core::Location::make({.lat = 30, .lon = lon}).value(),
          .ground = metres(0),
          .observed = metres(2),
          .modeled = error ? core::WetDry{core::Wet{metres(2 + *error)}}
                           : core::WetDry{core::Dry{}}};
}

/// Other breaks than the defaults', to edit to.
core::ErrorClasses edited() {
  return core::ErrorClasses::make({metres(-2), metres(-0.2), metres(-0.1),
                                   metres(0.05), metres(0.1), metres(0.2),
                                   metres(2)})
      .value();
}

void check_like_classify(const std::vector<core::HighWaterMark>& marks,
                         const core::ErrorClasses& classes) {
  const view::MarkPayload payload = view::hwm_payload(layer, marks, classes);
  CHECK(payload.classes() == classes);
  CHECK(std::ranges::equal(payload.categories(), marks, {}, {},
                           [&classes](const core::HighWaterMark& m) {
                             return core::classify(m, classes);
                           }));
  for (const HwmCategory category : core::every_hwm_category) {
    CHECK(std::cmp_equal(payload.count(category),
                         std::ranges::count(payload.categories(), category)));
  }
  const auto counts = core::every_hwm_category |
                      std::views::transform([&payload](HwmCategory c) {
                        return payload.count(c);
                      });
  CHECK(std::ranges::fold_left(counts, std::size_t{0}, std::plus{}) ==
        marks.size());
}

}  // namespace

TEST_CASE("a mark's feature says its layer and its class", "[view][marks]") {
  const std::vector marks{mark(-88, 0.6), mark(-87, std::nullopt),
                          mark(-86, -3)};
  const view::MarkPayload payload =
      view::hwm_payload(layer, marks, core::ErrorClasses::meters_default());
  CHECK(payload.layer() == layer);
  CHECK(
      payload.features() ==
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-88,30]},"properties":{"layer_7":true,"hwm_5":true}},)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-87,30]},"properties":{"layer_7":true,"hwm_dry":true}},)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-86,30]},"properties":{"layer_7":true,"hwm_0":true}})");
}

TEST_CASE("the payload's classes are classify's, after an edit too",
          "[view][marks]") {
  for (const char* const file :
       {"core/hwm/hwm_basic.csv", "core/hwm/hwm_ties.csv",
        "core/hwm/hwm_allDry.csv"}) {
    INFO(file);
    const auto read =
        io::read_hwm_csv(mov::test::fixture(file), core::LengthUnit::meter, {});
    REQUIRE(read);
    REQUIRE_FALSE(read->value.empty());
    check_like_classify(read->value, core::ErrorClasses::meters_default());
    check_like_classify(read->value, edited());
  }
}

TEST_CASE("a layer without a mark has no feature", "[view][marks]") {
  const view::MarkPayload payload =
      view::hwm_payload(layer, {}, core::ErrorClasses::feet_default());
  CHECK(payload.features().empty());
  CHECK(payload.categories().empty());
  CHECK(payload.count(HwmCategory::dry) == 0);
}

TEST_CASE("the source of marks joins the layers in their order",
          "[view][marks]") {
  const std::vector one{mark(-88, 0.6)};
  const std::vector other{mark(-87, std::nullopt)};
  const auto classes = core::ErrorClasses::meters_default();
  const auto a = view::hwm_payload(view::LayerId{1}, one, classes);
  const auto none = view::hwm_payload(view::LayerId{2}, {}, classes);
  const auto b = view::hwm_payload(view::LayerId{3}, other, classes);
  CHECK(view::mark_source(std::array{&a, &none, &b}) ==
        R"({"type":"FeatureCollection","features":[)" + a.features() + "," +
            b.features() + "]}");
  CHECK(view::mark_source({}) ==
        R"({"type":"FeatureCollection","features":[]})");
}

TEST_CASE("the breaks have as few decimals as keep them right",
          "[view][marks]") {
  using core::ErrorClasses;
  using core::LengthUnit;
  const auto decimals = [](const ErrorClasses& classes, LengthUnit unit) {
    return view::break_decimals(classes, unit);
  };
  CHECK(decimals(ErrorClasses::meters_default(), LengthUnit::meter) == 1);
  CHECK(decimals(ErrorClasses::feet_default(), LengthUnit::foot) == 1);
  CHECK(decimals(ErrorClasses::meters_default(), LengthUnit::foot) == 2);
  CHECK(decimals(ErrorClasses::feet_default(), LengthUnit::meter) == 2);
  // -0.2, -0.1, 0.05: two.
  CHECK(decimals(edited(), LengthUnit::meter) == 2);
  // Apart by a millimetre, right at two decimals and yet the same there.
  const auto close =
      ErrorClasses::make({metres(-1), metres(0), metres(0.001), metres(0.002),
                          metres(0.003), metres(1), metres(2)})
          .value();
  CHECK(decimals(close, LengthUnit::meter) == 3);
  const auto closest =
      ErrorClasses::make({metres(0), metres(1e-9), metres(2e-9), metres(3e-9),
                          metres(4e-9), metres(5e-9), metres(6e-9)})
          .value();
  CHECK(decimals(closest, LengthUnit::meter) == 9);
}
