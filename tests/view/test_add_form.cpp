// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What Add data asks, and the plan made of the answers (mov/view/add_form.hpp;
// docs/phase6-design.md section 2.3).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/cf_time.hpp"
#include "mov/io/detail/adcirc_schema.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/projection.hpp"
#include "mov/test/must.hpp"
#include "mov/view/add_form.hpp"
#include "mov/view/class_limits.hpp"
#include "mov/view/run_answers.hpp"
#include "mov/view/run_form.hpp"
#include "mov/view/settings.hpp"

namespace view = mov::view;
namespace core = mov::core;
using mov::io::FileType;

TEST_CASE("marks are asked for in the unit the user reads heights in",
          "[view][add_form]") {
  const view::MarkClassDefaults none;
  const view::MarksForm metric = marks_form(core::UnitSystem::metric, none);
  CHECK(metric.limits == view::limits_of(core::ErrorClasses::meters_default(),
                                         core::MarkUnit::meter));
  const view::MarksForm english = marks_form(core::UnitSystem::english, none);
  CHECK(english.limits == view::limits_of(core::ErrorClasses::feet_default(),
                                          core::MarkUnit::foot));
}

TEST_CASE("marks start with the user's classes for new layers in their unit",
          "[view][add_form]") {
  view::MarkClassDefaults kept;
  // Another set than the metres' own, for files in metres only.
  kept.set(core::MarkUnit::meter, core::ErrorClasses::feet_default());
  CHECK(view::classes_of(marks_form(core::UnitSystem::metric, kept).limits) ==
        core::ErrorClasses::feet_default());
  kept.set(core::MarkUnit::foot, core::ErrorClasses::meters_default());
  CHECK(view::classes_of(marks_form(core::UnitSystem::english, kept).limits) ==
        core::ErrorClasses::meters_default());
}

TEST_CASE("a form of marks is complete unless a limit cannot be right",
          "[view][add_form]") {
  view::MarksForm form =
      marks_form(core::MarkUnit::foot, view::MarkClassDefaults{});
  CHECK(view::state_of(form) == view::FormState::complete);
  CHECK(view::plan_of(form) ==
        view::LayerPlan{
            view::MarksPlan{.unit = core::MarkUnit::foot,
                            .classes = core::ErrorClasses::feet_default()}});
  form.limits.limits[2] =
      view::TypedLimit{.text = "low", .number = std::nullopt};
  CHECK(view::state_of(form) == view::FormState::wrong);
  CHECK_FALSE(view::plan_of(form));
}

TEST_CASE("only the plans of netCDF files are read on its queue",
          "[view][add_form]") {
  CHECK(view::reads_netcdf(view::AsDetected{FileType::station_netcdf}));
  CHECK_FALSE(view::reads_netcdf(view::AsDetected{FileType::imeds}));
  CHECK_FALSE(view::reads_netcdf(
      view::MarksPlan{.unit = core::MarkUnit::foot,
                      .classes = core::ErrorClasses::feet_default()}));
}

// ---- Outputs of ADCIRC ----

namespace {

using namespace std::chrono_literals;
using mov::io::AdcircKind;
using mov::test::must;

constexpr core::Time sep5 =
    std::chrono::sys_days{std::chrono::year{2004} / 9 / 5};

/// A form of three stations, whose answers are all given.
view::RunForm answered(view::RunFile read, mov::io::AxisOrder axes =
                                               mov::io::AxisOrder::automatic) {
  using enum view::AnsweredBy;
  view::RunForm form{
      .file = std::move(read),
      .run = {.crs = {.value = "4326", .by = user},
              .datum =
                  view::Answer{
                      .value = view::DatumAnswer{core::VerticalDatum::navd88},
                      .by = user},
              .units = view::Answer{.value = mov::io::AdcircUnits::english,
                                    .by = user},
              .start = {.value = {.date = "Sep 5, 2004", .time = "00:00"},
                        .by = user}},
      .axes = axes};
  form.places = view::PlaceAnswer{
      .asked = must(view::question_of(form)), .stations = 3, .exchanged = true};
  return form;
}

view::AsciiRun ascii(AdcircKind kind) {
  return {.found = {.header = {.snapshots = 2, .stations = 3, .columns = 1},
                    .steps = {.count = 2}},
          .kind = kind,
          .station_file = "stations.txt"};
}

view::NetcdfRun netcdf(mov::io::CfTimeUnit unit) {
  return {.found = {.kind = AdcircKind::elevation,
                    .stations = 3,
                    .steps = {.count = 2},
                    .time_units = mov::io::TimeUnitsAttr{
                        .text = "since",
                        .parsed = mov::io::CfTimeUnits{.unit = unit,
                                                       .epoch = sep5}}}};
}

view::RunPlan run_plan(const view::RunForm& form) {
  return std::get<view::RunPlan>(must(view::plan_of(form)));
}

}  // namespace

TEST_CASE("the plan of an ASCII output", "[view][add_form]") {
  const auto epsg = core::Epsg::wgs84();
  const view::RunPlan plan = run_plan(answered(ascii(AdcircKind::elevation)));
  CHECK(plan ==
        view::RunPlan{
            .read =
                view::AsciiRead{
                    .station_file = "stations.txt",
                    .crs = epsg,
                    .axes = mov::io::AxisOrder::automatic,
                    .request = {.kind = AdcircKind::elevation,
                                .cold_start = sep5,
                                .stations = core::StationSelection::all(3),
                                .units = mov::io::AdcircUnits::english}},
            .datum = core::VerticalDatum::navd88});
  CHECK_FALSE(view::reads_netcdf(plan));
  // A pressure has no datum, and neither has a correction, a height as it is.
  CHECK_FALSE(run_plan(answered(ascii(AdcircKind::pressure))).datum);
  CHECK_FALSE(
      run_plan(answered(ascii(AdcircKind::water_level_correction))).datum);
  // Without units there is no plan: a run on a grid can be in either.
  view::RunForm on_grid = answered(ascii(AdcircKind::ice));
  on_grid.run.units.reset();
  on_grid.run.crs.value = "26916";
  view::PlaceAnswer there = must(on_grid.places);
  there.asked = must(view::question_of(on_grid));
  on_grid.places = std::move(there);
  CHECK_FALSE(view::plan_of(on_grid));
}

TEST_CASE("the plan of a netCDF output has the user's order of x and y only",
          "[view][add_form]") {
  using mov::io::AdcircNcRequest;
  using mov::io::CfTimeUnit;
  const auto request = [](const view::RunForm& form) {
    return std::get<AdcircNcRequest>(run_plan(form).read);
  };
  const view::RunForm seconds = answered(netcdf(CfTimeUnit::second));
  CHECK(view::reads_netcdf(run_plan(seconds)));
  CHECK(run_plan(seconds).datum == core::VerticalDatum::navd88);
  CHECK(request(seconds).cold_start == sep5);
  // The reader finds it, whatever a look came to, and warns where it must.
  CHECK(request(seconds).axes == mov::io::AxisOrder::automatic);
  CHECK(request(
            answered(netcdf(CfTimeUnit::second), mov::io::AxisOrder::exchanged))
            .axes == mov::io::AxisOrder::exchanged);
  // A cold start is of seconds: another unit is the file's own business.
  CHECK_FALSE(request(answered(netcdf(CfTimeUnit::hour))).cold_start);
}

TEST_CASE("a form has a plan only when it is complete", "[view][add_form]") {
  view::RunForm form = answered(ascii(AdcircKind::elevation));
  CHECK(view::state_of(form) == view::FormState::complete);
  form.run.datum.reset();
  CHECK(view::state_of(form) == view::FormState::open);
  CHECK_FALSE(view::plan_of(form));
  form.run.start.value.date = "soon";
  CHECK(view::state_of(form) == view::FormState::wrong);
  CHECK_FALSE(view::plan_of(form));
}

TEST_CASE("a layer states the datum that was answered", "[view][add_form]") {
  const auto schema = mov::io::detail::adcirc_schema(
      AdcircKind::elevation, mov::io::CrsKind::geographic, {});
  const view::LayerPlan plan = run_plan(answered(ascii(AdcircKind::elevation)));
  const core::SeriesSettings levels = view::settings_of(plan, schema).value();
  CHECK(levels.column(core::ColumnIndex{0}).stated ==
        core::ColumnStatement{.datum = core::VerticalDatum::navd88});
  CHECK(view::settings_of(view::AsDetected{FileType::imeds}, schema).value() ==
        core::SeriesSettings::as_read(schema));
  // A series without a datum cannot have one stated: the plan is of another
  // table.
  const auto currents = mov::io::detail::adcirc_schema(
      AdcircKind::velocity, mov::io::CrsKind::geographic, {});
  const core::SeriesSettings others = view::settings_of(plan, currents).value();
  CHECK(others.column(core::ColumnIndex{0}).stated == core::ColumnStatement{});
}

TEST_CASE("marks never go unseen: their unit is the user's",
          "[view][add_form]") {
  CHECK_FALSE(view::may_go_unseen(
      marks_form(core::UnitSystem::english, view::MarkClassDefaults{})));
  CHECK(view::may_go_unseen(answered(ascii(AdcircKind::elevation))));
}
