// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Test-only readers for the HWM fixtures (tests/fixtures/core/hwm). The real
// HWM file parser is io's; this one reads only the five or six numeric
// columns of the fixtures and aborts the test on anything else.

#pragma once

#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <string>
#include <vector>

#include "golden_fixture.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/test/fixture.hpp"

namespace mov::test {

/// Columns: lon, lat, ground, observed, modeled[, difference (ignored)].
[[nodiscard]] inline std::vector<mov::core::HighWaterMark> load_hwm_csv(
    const std::string& name, mov::core::LengthUnit unit) {
  std::ifstream file{fixture("core/hwm/" + name)};
  REQUIRE(file.is_open());
  std::vector<mov::core::HighWaterMark> marks;
  for (std::string line; std::getline(file, line);) {
    const auto columns = split(line, ',');
    REQUIRE((columns.size() == 5 or columns.size() == 6));
    const auto where = mov::core::Location::make(
        {.lat = parse_number(columns[1]), .lon = parse_number(columns[0])});
    REQUIRE(where.has_value());
    // The same boundary a real reader uses.
    const auto ground =
        mov::core::checked_elevation(parse_number(columns[2]), unit);
    const auto observed =
        mov::core::checked_elevation(parse_number(columns[3]), unit);
    const auto modeled = mov::core::model_value(parse_number(columns[4]), unit);
    REQUIRE(ground.has_value());
    REQUIRE(observed.has_value());
    REQUIRE(modeled.has_value());
    marks.push_back(mov::core::HighWaterMark{.location = *where,
                                             .ground = *ground,
                                             .observed = *observed,
                                             .modeled = *modeled});
  }
  return marks;
}

}  // namespace mov::test
