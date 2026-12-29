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
#include "mov/core/meta.hpp"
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
#include "mov/view/run_form.hpp"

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
  CHECK(view::state_of(view::MarksForm{core::LengthUnit::foot}) ==
        view::FormState::complete);
  CHECK(view::plan_of(view::MarksForm{core::LengthUnit::foot}) ==
        view::LayerPlan{
            view::MarksPlan{.unit = core::LengthUnit::foot,
                            .classes = core::ErrorClasses::feet_default()}});
  CHECK(view::plan_of(view::MarksForm{core::LengthUnit::meter}) ==
        view::LayerPlan{
            view::MarksPlan{.unit = core::LengthUnit::meter,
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

// ---- Outputs of ADCIRC ----

namespace {

using namespace std::chrono_literals;
using mov::io::AdcircKind;
using mov::test::must;

constexpr core::Time sep5 =
    std::chrono::sys_days{std::chrono::year{2004} / 9 / 5};

/// A form of three stations, whose answers are all given.
view::RunForm answered(view::RunFile file, bool exchanged = false) {
  view::RunForm form{
      .file = std::move(file),
      .run = {.crs = "4326",
              .datum = view::DatumAnswer{core::VerticalDatum::navd88},
              .start = {.date = "Sep 5, 2004", .time = "00:00"}}};
  form.places = view::PlaceAnswer{.asked = must(view::question_of(form)),
                                  .stations = 3,
                                  .exchanged = exchanged};
  return form;
}

view::AsciiRun ascii(AdcircKind kind) {
  return {.found = {.header = {.snapshots = 2, .stations = 3, .columns = 1},
                    .steps = {.count = 2}},
          .kind = kind,
          .heights = core::LengthUnit::foot,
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
                    .request = {.kind = AdcircKind::elevation,
                                .cold_start = sep5,
                                .stations = core::StationSelection::all(3),
                                .heights = mov::io::HeightUnit::not_stated}},
            .heights = {.unit = core::Unit{core::LengthUnit::foot},
                        .datum = core::VerticalDatum::navd88}});
  CHECK_FALSE(view::reads_netcdf(plan));
  // A pressure has neither a height's unit nor a datum.
  CHECK(run_plan(answered(ascii(AdcircKind::pressure))).heights ==
        core::ColumnStatement{});
  // A correction is a height above no datum.
  CHECK(run_plan(answered(ascii(AdcircKind::water_level_correction))).heights ==
        core::ColumnStatement{.unit = core::Unit{core::LengthUnit::foot}});
}

TEST_CASE("the plan of a netCDF output has what was looked at",
          "[view][add_form]") {
  using mov::io::AdcircNcRequest;
  using mov::io::CfTimeUnit;
  const auto request = [](const view::RunForm& form) {
    return std::get<AdcircNcRequest>(run_plan(form).read);
  };
  const view::RunForm seconds = answered(netcdf(CfTimeUnit::second));
  CHECK(view::reads_netcdf(run_plan(seconds)));
  CHECK(run_plan(seconds).heights ==
        core::ColumnStatement{.datum = core::VerticalDatum::navd88});
  CHECK(request(seconds).cold_start == sep5);
  CHECK(request(seconds).axes == mov::io::AxisOrder::as_written);
  CHECK(request(answered(netcdf(CfTimeUnit::second), true)).axes ==
        mov::io::AxisOrder::exchanged);
  // A cold start is of seconds: another unit is the file's own business.
  CHECK_FALSE(request(answered(netcdf(CfTimeUnit::hour))).cold_start);
}

TEST_CASE("a form has a plan only when it is complete", "[view][add_form]") {
  view::RunForm form = answered(ascii(AdcircKind::elevation));
  CHECK(view::state_of(form) == view::FormState::complete);
  form.run.datum.reset();
  CHECK(view::state_of(form) == view::FormState::open);
  CHECK_FALSE(view::plan_of(form));
  form.run.start.date = "soon";
  CHECK(view::state_of(form) == view::FormState::wrong);
  CHECK_FALSE(view::plan_of(form));
}

TEST_CASE("a layer states what was answered and the file leaves open",
          "[view][add_form]") {
  using mov::io::HeightUnit;
  const auto schema = [](HeightUnit heights) {
    return mov::io::detail::adcirc_schema(AdcircKind::elevation,
                                          mov::io::CrsKind::geographic,
                                          {.heights = heights});
  };
  const view::LayerPlan plan = run_plan(answered(ascii(AdcircKind::elevation)));
  const auto stated = [&](const std::vector<core::SeriesMeta>& meta) {
    const core::SeriesSettings settings = view::settings_of(plan, meta);
    return settings.column(core::ColumnIndex{0}).stated;
  };
  CHECK(stated(schema(HeightUnit::not_stated)) ==
        core::ColumnStatement{.unit = core::Unit{core::LengthUnit::foot},
                              .datum = core::VerticalDatum::navd88});
  CHECK(stated(schema(HeightUnit::meters)) ==
        core::ColumnStatement{.datum = core::VerticalDatum::navd88});
  const auto meta = schema(HeightUnit::meters);
  CHECK(view::settings_of(view::AsDetected{FileType::imeds}, meta) ==
        core::SeriesSettings::as_read(meta));
}
