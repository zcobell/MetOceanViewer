// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What Add data asks, and the plan made of the answers (mov/view/add_form.hpp;
// docs/phase6-design.md section 2.3).

#include <catch2/catch_test_macros.hpp>
#include <variant>

#include "mov/core/hwm.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/file_type.hpp"
#include "mov/view/add_form.hpp"

namespace view = mov::view;
namespace core = mov::core;
using mov::io::FileType;

TEST_CASE("marks are asked for in the unit the user reads heights in",
          "[view][add_form]") {
  CHECK(view::marks_form(core::UnitSystem::metric).unit ==
        core::LengthUnit::meter);
  CHECK(view::marks_form(core::UnitSystem::english).unit ==
        core::LengthUnit::foot);
}

TEST_CASE("a form of marks is complete, its classes the unit's",
          "[view][add_form]") {
  const auto feet = view::complete(view::MarksForm{core::LengthUnit::foot});
  REQUIRE(feet);
  CHECK(*feet == view::LayerPlan{view::MarksPlan{
                     .unit = core::LengthUnit::foot,
                     .classes = core::ErrorClasses::feet_default()}});
  const auto metric = view::complete(view::MarksForm{core::LengthUnit::meter});
  REQUIRE(metric);
  CHECK(*metric == view::LayerPlan{view::MarksPlan{
                       .unit = core::LengthUnit::meter,
                       .classes = core::ErrorClasses::meters_default()}});
}

TEST_CASE("only the plans of netCDF files are read on its queue",
          "[view][add_form]") {
  CHECK(view::reads_netcdf(view::AsDetected{FileType::station_netcdf}));
  CHECK_FALSE(view::reads_netcdf(view::AsDetected{FileType::imeds}));
  CHECK_FALSE(view::reads_netcdf(
      view::MarksPlan{.unit = core::LengthUnit::foot,
                      .classes = core::ErrorClasses::feet_default()}));
}
