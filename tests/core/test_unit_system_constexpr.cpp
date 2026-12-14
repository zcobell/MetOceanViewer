// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for mov/core/unit_system.hpp: the unit table of each
// system and which daily statistics take an affine conversion.

#include <catch2/catch_test_macros.hpp>

#include "mov/core/daily_series.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"

using mov::core::DischargeUnit;
using mov::core::LengthUnit;
using mov::core::on_unit_scale;
using mov::core::PressureUnit;
using mov::core::SpeedUnit;
using mov::core::statistic_scale;
using mov::core::StatisticScale;
using mov::core::SystemUnits;
using mov::core::TemperatureUnit;
using mov::core::units_of;
using mov::core::UnitSystem;
using mov::core::usgs::StatisticId;

TEST_CASE("units_of: metric is the registry's canonical units",
          "[core][unit_system]") {
  STATIC_REQUIRE(
      units_of(UnitSystem::metric) ==
      SystemUnits{.length = LengthUnit::meter,
                  .distance = LengthUnit::meter,
                  .speed = SpeedUnit::meter_per_second,
                  .pressure = PressureUnit::hectopascal,
                  .temperature = TemperatureUnit::celsius,
                  .discharge = DischargeUnit::cubic_meter_per_second});
}

TEST_CASE("units_of: English is CO-OPS's units=english and cfs",
          "[core][unit_system]") {
  STATIC_REQUIRE(
      units_of(UnitSystem::english) ==
      SystemUnits{.length = LengthUnit::foot,
                  .distance = LengthUnit::nautical_mile,
                  .speed = SpeedUnit::knot,
                  .pressure = PressureUnit::millibar,
                  .temperature = TemperatureUnit::fahrenheit,
                  .discharge = DischargeUnit::cubic_foot_per_second});
}

TEST_CASE("on_unit_scale: the point statistics only", "[core][unit_system]") {
  STATIC_REQUIRE(on_unit_scale(StatisticId::maximum()));
  STATIC_REQUIRE(on_unit_scale(StatisticId::minimum()));
  STATIC_REQUIRE(on_unit_scale(StatisticId::mean()));
  STATIC_REQUIRE(on_unit_scale(StatisticId::mode()));
  STATIC_REQUIRE(on_unit_scale(StatisticId::median()));
  STATIC_REQUIRE(on_unit_scale(StatisticId::instantaneous()));
  STATIC_REQUIRE(not on_unit_scale(StatisticId::sum()));
  STATIC_REQUIRE(not on_unit_scale(StatisticId::standard_deviation()));
  STATIC_REQUIRE(not on_unit_scale(StatisticId::make("01900").value()));
}

TEST_CASE("statistic_scale: points, spreads and the rest",
          "[core][unit_system]") {
  STATIC_REQUIRE(statistic_scale(StatisticId::mean()) == StatisticScale::point);
  STATIC_REQUIRE(statistic_scale(StatisticId::sum()) == StatisticScale::spread);
  STATIC_REQUIRE(statistic_scale(StatisticId::standard_deviation()) ==
                 StatisticScale::spread);
  STATIC_REQUIRE(statistic_scale(StatisticId::make("00010").value()) ==
                 StatisticScale::unknown);
}
