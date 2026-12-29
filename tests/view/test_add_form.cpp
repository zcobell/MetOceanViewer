// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What Add data asks, and the plan made of the answers (mov/view/add_form.hpp;
// docs/phase6-design.md section 2.3).

#include <catch2/catch_test_macros.hpp>
#include <variant>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/file_type.hpp"
#include "mov/view/add_form.hpp"
#include "mov/view/settings.hpp"

namespace view = mov::view;
namespace core = mov::core;
using mov::io::FileType;

TEST_CASE("marks are asked for in the unit the user reads heights in",
          "[view][add_form]") {
  const view::MarkClassDefaults none;
  const view::MarksForm metric = marks_form(core::UnitSystem::metric, none);
  CHECK(metric.unit == core::MarkUnit::meter);
  CHECK(metric.classes == core::ErrorClasses::meters_default());
  const view::MarksForm english = marks_form(core::UnitSystem::english, none);
  CHECK(english.unit == core::MarkUnit::foot);
  CHECK(english.classes == core::ErrorClasses::feet_default());
}

TEST_CASE("marks start with the user's classes for new layers in their unit",
          "[view][add_form]") {
  view::MarkClassDefaults kept;
  // Another set than the metres' own, for files in metres only.
  kept.set(core::MarkUnit::meter, core::ErrorClasses::feet_default());
  CHECK(marks_form(core::UnitSystem::metric, kept).classes ==
        core::ErrorClasses::feet_default());
  kept.set(core::MarkUnit::foot, core::ErrorClasses::meters_default());
  CHECK(marks_form(core::UnitSystem::english, kept).classes ==
        core::ErrorClasses::meters_default());
}

TEST_CASE("a form of marks is complete with its classes",
          "[view][add_form]") {
  view::MarksForm form{.unit = core::MarkUnit::foot,
                       .classes = core::ErrorClasses::feet_default()};
  const auto plan = view::complete(form);
  REQUIRE(plan);
  CHECK(*plan == view::LayerPlan{view::MarksPlan{
                     .unit = core::MarkUnit::foot,
                     .classes = core::ErrorClasses::feet_default()}});
  form.classes.reset();
  const auto lacking = view::complete(form);
  REQUIRE_FALSE(lacking);
  CHECK(lacking.error() == std::vector{view::MissingOption::classes});
}

TEST_CASE("only the plans of netCDF files are read on its queue",
          "[view][add_form]") {
  CHECK(view::reads_netcdf(view::AsDetected{FileType::station_netcdf}));
  CHECK_FALSE(view::reads_netcdf(view::AsDetected{FileType::imeds}));
  CHECK_FALSE(view::reads_netcdf(
      view::MarksPlan{.unit = core::MarkUnit::foot,
                      .classes = core::ErrorClasses::feet_default()}));
}
