// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// hwm_payload: a feature per mark with its layer and its class, which is
// core::classify's; the counts; the source of several layers; and the next
// mark of a class.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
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

TEST_CASE("a mark's feature says its layer and its class, the first mark last",
          "[view][marks]") {
  const std::vector marks{mark(-88, 0.6), mark(-87, std::nullopt),
                          mark(-86, -3)};
  const view::MarkPayload payload =
      view::hwm_payload(layer, marks, core::ErrorClasses::meters_default());
  CHECK(payload.layer() == layer);
  CHECK(
      payload.features() ==
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-86,30]},"properties":{"layer_7":true,"hwm_0":true}},)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-87,30]},"properties":{"layer_7":true,"hwm_dry":true}},)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-88,30]},"properties":{"layer_7":true,"hwm_5":true}})");
}

TEST_CASE("the payload's classes are classify's, after an edit too",
          "[view][marks]") {
  // Counted by hand, dry first: what classify says of itself is no proof.
  using Counts = std::array<std::size_t, core::every_hwm_category.size()>;
  for (const auto& [file, expected] :
       {std::pair{"core/hwm/hwm_basic.csv", Counts{2, 0, 0, 1, 1, 1, 2, 0, 1}},
        std::pair{"core/hwm/hwm_ties.csv", Counts{0, 0, 1, 1, 1, 1, 1, 1, 1}},
        std::pair{"core/hwm/hwm_allDry.csv", Counts{3}}}) {
    INFO(file);
    const auto read =
        io::read_hwm_csv(mov::test::fixture(file), core::LengthUnit::meter, {});
    REQUIRE(read);
    REQUIRE_FALSE(read->value.empty());
    check_like_classify(read->value, core::ErrorClasses::meters_default());
    check_like_classify(read->value, edited());
    const view::MarkPayload payload = view::hwm_payload(
        layer, read->value, core::ErrorClasses::meters_default());
    CHECK(std::ranges::equal(
        core::every_hwm_category, expected, {},
        [&payload](HwmCategory c) { return payload.count(c); }));
  }
}

TEST_CASE("a layer without a mark has no feature", "[view][marks]") {
  const view::MarkPayload payload =
      view::hwm_payload(layer, {}, core::ErrorClasses::feet_default());
  CHECK(payload.features().empty());
  CHECK(payload.categories().empty());
  CHECK(payload.count(HwmCategory::dry) == 0);
}

TEST_CASE("the source of marks ends with the first layer, to be on top",
          "[view][marks]") {
  const std::vector one{mark(-88, 0.6)};
  const std::vector other{mark(-87, std::nullopt)};
  const auto classes = core::ErrorClasses::meters_default();
  const auto a = view::hwm_payload(view::LayerId{1}, one, classes);
  const auto none = view::hwm_payload(view::LayerId{2}, {}, classes);
  const auto b = view::hwm_payload(view::LayerId{3}, other, classes);
  CHECK(view::mark_source(std::array{&a, &none, &b}) ==
        R"({"type":"FeatureCollection","features":[)" + b.features() + "," +
            a.features() + "]}");
  CHECK(view::mark_source({}) ==
        R"({"type":"FeatureCollection","features":[]})");
}

TEST_CASE("the next mark of a class goes round", "[view][marks]") {
  using enum HwmCategory;
  using Next = std::optional<std::uint32_t>;
  constexpr std::array marks{bin4, dry, bin4, bin7, bin4, bin5};
  struct Row {
    HwmCategory category;
    Next after;
    Next next;
  };
  for (const auto& [category, after, next] : {
           Row{.category = bin4, .after = std::nullopt, .next = 0},
           Row{.category = bin4, .after = 0, .next = 2},
           Row{.category = bin4, .after = 2, .next = 4},
           Row{.category = bin4, .after = 4, .next = 0},
           // From a mark of another class.
           Row{.category = bin4, .after = 1, .next = 2},
           Row{.category = bin4, .after = 5, .next = 0},
           // The only one leads to itself.
           Row{.category = dry, .after = 1, .next = 1},
           Row{.category = bin5, .after = 5, .next = 5},
           Row{.category = bin7, .after = 4, .next = 3},
           Row{.category = bin0, .after = std::nullopt, .next = std::nullopt},
           Row{.category = bin0, .after = 3, .next = std::nullopt},
           // No mark's place.
           Row{.category = bin5, .after = 6, .next = 5},
           Row{.category = bin5, .after = UINT32_MAX, .next = 5},
       }) {
    INFO("class " << static_cast<int>(category) << " after "
                  << (after ? std::to_string(*after) : "none"));
    CHECK(view::next_mark(marks, category, after) == next);
  }
  CHECK(view::next_mark({}, bin4, std::nullopt) == std::nullopt);
  CHECK(view::next_mark({}, bin4, 0) == std::nullopt);
}
