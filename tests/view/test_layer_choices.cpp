// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the user can state of a file's series (mov/view/layer_choices.hpp).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <ranges>
#include <string_view>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/view/layer_choices.hpp"

namespace core = mov::core;
namespace view = mov::view;
using Names = std::vector<std::string_view>;

namespace {

/// What the menu shows. The units outlive the names.
Names symbols(const std::vector<core::Unit>& units) {
  return core::to_vector(units |
                         std::views::transform([](const core::Unit& unit) {
                           return core::symbol(unit);
                         }));
}

}  // namespace

TEST_CASE("every datum that means the same at two stations can be chosen",
          "[view][choices]") {
  CHECK(core::to_vector(view::datum_choices |
                        std::views::transform([](core::VerticalDatum datum) {
                          return core::to_string(datum);
                        })) == Names{"NAVD88", "NGVD29", "IGLD85", "MSL", "LAT",
                                     "MLLW", "MLW", "MTL", "DTL", "MHW", "MHHW",
                                     "HAT", "ODN", "NHN", "NN", "NN2000", "AHD",
                                     "TP", "CGVD28", "CGVD2013"});
}

TEST_CASE("every quantity but a difference can be chosen", "[view][choices]") {
  const auto choices = view::quantity_choices();
  CHECK(choices.size() == static_cast<std::size_t>(core::Quantity::difference));
  CHECK(choices.front() == core::Quantity::water_level);
  CHECK_FALSE(std::ranges::contains(choices, core::Quantity::difference));
}

TEST_CASE("a quantity is offered the units that measure it",
          "[view][choices]") {
  const auto of = [](core::Quantity q) { return view::unit_choices(q); };
  const auto level = of(core::Quantity::water_level);
  CHECK(symbols(level) == Names{"m", "ft", "in"});
  const auto visibility = of(core::Quantity::visibility);
  CHECK(symbols(visibility) == Names{"m", "ft", "in", "km", "mi", "nmi"});
  const auto direction = of(core::Quantity::wind_direction);
  CHECK(symbols(direction) == Names{"degree"});
  for (const core::Quantity q : view::quantity_choices()) {
    CAPTURE(core::token(q));
    CHECK_FALSE(of(q).empty());
  }
}

TEST_CASE("without a quantity every unit is offered", "[view][choices]") {
  const auto any = view::unit_choices(core::GenericQuantity::value());
  const Names names = symbols(any);
  CHECK(std::ranges::contains(names, "m"));
  CHECK(std::ranges::contains(names, "kt"));
  CHECK(std::ranges::contains(names, "percent"));
}
