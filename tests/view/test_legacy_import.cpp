// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What becomes of a session of MetOceanViewer 4
// (mov/view/legacy_import.hpp).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/io/line_style.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/legacy_import.hpp"
#include "mov/view/line_style.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using namespace std::chrono_literals;
using Catch::Matchers::WithinRel;
using mov::test::must;

constexpr core::Time sep5 =
    std::chrono::sys_days{std::chrono::year{2004} / 9 / 5};

[[nodiscard]] io::LegacyPath openable(const std::string& name) {
  return {.stored = name,
          .file_name = name,
          .location = io::OpenableFile{std::filesystem::path{"runs"} / name}};
}
[[nodiscard]] io::LegacyRow row_of(io::LegacyFileKind kind) {
  return {.file = openable("data"),
          .name = "Ike",
          .color = std::nullopt,
          .kind = io::LegacyKindHint{kind},
          .cold_start = std::nullopt,
          .station_file = std::nullopt,
          .crs = std::nullopt,
          .calibration = std::nullopt,
          .time_shift = std::nullopt,
          .shown = true,
          .line_style = std::nullopt,
          .dflow = std::nullopt,
          .unusable = {}};
}

[[nodiscard]] core::SeriesMeta meta(
    core::QuantityId quantity, std::optional<core::Unit> unit = std::nullopt) {
  return core::SeriesMeta::make(
      {.quantity = std::move(quantity), .unit = std::move(unit)});
}
const core::SeriesMeta level =
    meta(core::Quantity::water_level, core::LengthUnit::meter);
const core::SeriesMeta level_in_feet =
    meta(core::Quantity::water_level, core::LengthUnit::foot);
const core::SeriesMeta unnamed = meta(core::GenericQuantity::value());

[[nodiscard]] view::LegacyDrawing drawn_with(double scale, double offset) {
  return {.calibration = must(
              core::Calibration::make({.scale = scale, .offset = offset}))};
}

/// The layer of a file with the series `schema` that v4 drew as `drawn` says.
[[nodiscard]] view::ImportedSeries imported(
    const std::vector<core::SeriesMeta>& schema,
    const view::LegacyDrawing& drawn, bool is_run = false) {
  return view::imported_series(schema, core::SeriesSettings::as_read(schema),
                               drawn, is_run);
}
/// The first series' settings.
[[nodiscard]] core::ColumnSettings first(const view::ImportedSeries& series) {
  return series.settings.column(core::ColumnIndex{0});
}

/// A number as v4 stored it: through a text of six digits.
[[nodiscard]] double stored(double number) {
  const std::string text = std::format("{:.6g}", number);
  double out = 0.0;
  std::from_chars(text.data(), text.data() + text.size(), out);
  return out;
}

}  // namespace

TEST_CASE("a row fills in what a run is asked", "[view][legacy_import]") {
  io::LegacyRow row = row_of(io::LegacyFileKind::adcirc_ascii);
  row.color = io::LegacyColor{.red = 1, .green = 2, .blue = 3};
  row.cold_start = sep5 + 6h;
  row.station_file = openable("elev_stat.151");
  row.crs = core::Epsg::make(26915).value();
  row.time_shift = -5h;
  row.shown = false;
  row.line_style = io::LineStyle::long_dashes;
  row.unusable = {{.setting = io::LegacySetting::multiplier, .found = "x"}};

  const view::ImportedRow got = view::import_row(row);
  CHECK(got.file == row.file);
  CHECK(got.station_file == row.station_file);
  CHECK(got.unusable == row.unusable);
  CHECK(got.seed.answers.crs.value == "26915");
  CHECK(got.seed.answers.start.value ==
        view::StartEntry{.date = "Sep 5, 2004", .time = "06:00"});
  CHECK(got.seed.station_file ==
        std::optional{std::filesystem::path{"runs"} / "elev_stat.151"});
  CHECK(got.seed.shift == std::optional{std::chrono::milliseconds{-5h}});
  CHECK(
      got.looks ==
      view::LayerLooks{.name = "Ike",
                       .color = view::OwnColor{.red = 1, .green = 2, .blue = 3},
                       .line = view::LineStyle::long_dashes,
                       .shown = false});
  CHECK(got.drawn == view::LegacyDrawing{.shift = -5h});
  CHECK(got.claims == view::LegacyClaims{.kind = row.kind, .start = sep5 + 6h});
}

TEST_CASE("a row that says nothing asks for nothing special",
          "[view][legacy_import]") {
  io::LegacyRow row = row_of(io::LegacyFileKind::imeds);
  row.kind.reset();
  const view::ImportedRow got = view::import_row(row);
  CHECK(got.seed == view::RunSeed{});
  CHECK(got.looks == view::LayerLooks{.name = "Ike"});
  CHECK(got.drawn == view::LegacyDrawing{});
  CHECK(got.claims == view::LegacyClaims{});
  // A shift by nothing is no question.
  row.time_shift = 0ms;
  CHECK_FALSE(view::import_row(row).seed.shift.has_value());
}

TEST_CASE("the moment that a row was added is no start of a run",
          "[view][legacy_import]") {
  io::LegacyRow row = row_of(io::LegacyFileKind::adcirc_netcdf);
  const auto start = [&row] {
    const view::ImportedRow got = view::import_row(row);
    CHECK(got.claims.start.has_value() !=
          got.seed.answers.start.value.date.empty());
    return got.claims.start;
  };
  row.cold_start = sep5;
  CHECK(start() == sep5);
  row.cold_start = sep5 + 21h + 12min + 37s;
  CHECK_FALSE(start().has_value());
  // Of a file that is no run, whatever it is.
  row = row_of(io::LegacyFileKind::imeds);
  row.cold_start = sep5;
  CHECK_FALSE(start().has_value());
}

TEST_CASE("a station file on another computer is not looked for",
          "[view][legacy_import]") {
  io::LegacyRow row = row_of(io::LegacyFileKind::adcirc_ascii);
  const io::LegacyLocation elsewhere =
      GENERATE(io::LegacyLocation{io::NetworkFile{
                   .path = "//server/runs/stations.txt", .server = "server"}},
               io::LegacyLocation{io::ForeignFile{}});
  row.station_file = io::LegacyPath{.stored = "stations.txt",
                                    .file_name = "stations.txt",
                                    .location = elsewhere};
  const view::ImportedRow got = view::import_row(row);
  CHECK_FALSE(got.seed.station_file.has_value());
  CHECK(got.station_file == row.station_file);
}

TEST_CASE("a factor of v4's menu only changed the unit",
          "[view][legacy_import]") {
  using enum core::LengthUnit;
  using enum core::SpeedUnit;
  using enum core::PressureUnit;
  using enum core::Quantity;
  struct Case {
    core::Quantity quantity;
    core::Unit from;
    double factor;
    core::Unit to;
  };
  // Each of the menu.
  const Case c =
      GENERATE(Case{water_level, meter, 3.28084, foot},
               Case{water_level, foot, 0.3048, meter},
               Case{water_level, meter, 39.3701, inch},
               Case{water_level, foot, 12.0, inch},
               Case{water_level, statute_mile, 1609.34, meter},
               Case{water_level, statute_mile, 5280.0, foot},
               Case{water_level, kilometer, 0.621371, statute_mile},
               Case{water_level, statute_mile, 1.60934, kilometer},
               Case{wind_speed, meter_per_second, 2.23694, mile_per_hour},
               Case{wind_speed, mile_per_hour, 0.44704, meter_per_second},
               Case{wind_speed, mile_per_hour, 1.46667, foot_per_second},
               Case{wind_speed, meter_per_second, 1.94384, knot},
               Case{wind_speed, knot, 0.514444, meter_per_second},
               Case{wind_speed, meter_per_second, 3.28084, foot_per_second},
               Case{wind_speed, foot_per_second, 0.3048, meter_per_second},
               Case{wind_speed, foot_per_second, 0.592484, knot},
               Case{wind_speed, knot, 1.68781, foot_per_second},
               Case{air_pressure, meter_of_water, 98.07, millibar},
               Case{air_pressure, millibar, 0.010197, meter_of_water},
               Case{air_pressure, meter_of_water, 9806.38, pascal},
               Case{air_pressure, pascal, 0.00010197442889221, meter_of_water},
               Case{air_pressure, millibar, 100.0, pascal},
               Case{air_pressure, pascal, 0.01, millibar});
  CAPTURE(c.factor);
  const core::SeriesMeta of = meta(c.quantity, c.from);
  const auto got = imported({of}, drawn_with(stored(c.factor), 0.5));
  CHECK_FALSE(got.lost.has_value());
  CHECK_FALSE(first(got).scale.has_value());
  // v4 drew value * factor + 0.5 in the other unit. So does the layer, but for
  // what v4's factors were off by.
  const double value = 2.0;
  const core::Affine shown = core::conversion(c.from, c.to).value();
  CHECK_THAT(shown(core::adjusted_value(value, of, first(got))),
             WithinRel((value * c.factor) + 0.5, 1e-4));
  // Alone it leaves the layer as the file has it.
  CHECK(imported({of}, drawn_with(stored(c.factor), 0.0)).settings ==
        core::SeriesSettings::as_read(std::vector{of}));
}

TEST_CASE("hPa and mbar are one unit", "[view][legacy_import]") {
  const auto got = imported(
      {meta(core::Quantity::air_pressure, core::PressureUnit::hectopascal)},
      drawn_with(100.0, 0.0));
  CHECK_FALSE(first(got).scale.has_value());
}

TEST_CASE("any other factor is the series' scale", "[view][legacy_import]") {
  struct Case {
    core::SeriesMeta of;
    double scale;
  };
  const Case c = GENERATE(Case{level, 1.05}, Case{level, -1.0},
                          // One of the menu, but from another unit than the
                          // file's, or from nobody knows which.
                          Case{level_in_feet, 3.28084}, Case{unnamed, 3.28084},
                          Case{level, 3.28});
  CAPTURE(c.scale);
  const auto got = imported({c.of}, drawn_with(c.scale, 0.25));
  CHECK_FALSE(got.lost.has_value());
  CHECK(first(got).scale == c.scale);
  // As v4 drew it.
  CHECK(core::adjusted_value(2.0, c.of, first(got)) == (2.0 * c.scale) + 0.25);
}

TEST_CASE("a factor that is nearly one of the menu is told, and stays",
          "[view][legacy_import]") {
  using enum core::LengthUnit;
  const double typed = GENERATE(3.281, 3.2808, 3.28);
  CAPTURE(typed);
  const auto got = imported({level}, drawn_with(typed, 0.0));
  CHECK(first(got).scale == typed);
  CHECK(must(got.near_menu) ==
        view::NearMenuFactor{.kept = typed, .from = meter, .to = foot});
  // From another unit than the file's, or from nobody knows which.
  CHECK_FALSE(
      imported({level_in_feet}, drawn_with(typed, 0.0)).near_menu.has_value());
  CHECK_FALSE(
      imported({unnamed}, drawn_with(typed, 0.0)).near_menu.has_value());
  // One of the menu is no factor any more, and these are others.
  const double other = GENERATE(3.28084, 1.05, 3.2, 1.0);
  CAPTURE(other);
  CHECK_FALSE(imported({level}, drawn_with(other, 0.0)).near_menu.has_value());
}

TEST_CASE("v4's y shift moves the series", "[view][legacy_import]") {
  const auto raised = imported({level}, drawn_with(1.0, 0.5));
  CHECK(first(raised) ==
        core::ColumnSettings{.shift = core::Raise{core::Length::in(
                                 0.5, core::LengthUnit::meter)}});
  const auto added = imported({unnamed}, drawn_with(1.0, 0.5));
  CHECK(first(added) ==
        core::ColumnSettings{.shift = core::PlainOffset{.by = 0.5}});
}

TEST_CASE("what is stated of the file stays, and counts",
          "[view][legacy_import]") {
  const std::vector schema{unnamed};
  const core::ColumnStatement feet{.quantity = core::Quantity::water_level,
                                   .unit = core::LengthUnit::foot,
                                   .datum = core::VerticalDatum::msl};
  const auto settings =
      core::SeriesSettings::make(schema, {.columns = {{.stated = feet}}})
          .value();
  const auto got =
      view::imported_series(schema, settings, drawn_with(0.3048, 0.3048), true);
  CHECK(first(got).stated == feet);
  CHECK_FALSE(first(got).scale.has_value());
  CHECK_THAT(core::adjusted_value(0.0, unnamed, first(got)), WithinRel(1.0));
}

TEST_CASE("the components of a wind do not take what was done to its speed",
          "[view][legacy_import]") {
  using enum core::Quantity;
  const std::vector wind{meta(wind_u, core::SpeedUnit::meter_per_second),
                         meta(wind_v, core::SpeedUnit::meter_per_second)};
  const auto as_read = core::SeriesSettings::as_read(wind);
  // Only the unit: nothing is lost.
  const auto knots = imported(wind, drawn_with(1.94384, 0.0));
  CHECK(knots.settings == as_read);
  CHECK_FALSE(knots.lost.has_value());
  CHECK_FALSE(imported(wind, {}).lost.has_value());

  const auto faster = imported(wind, drawn_with(1.05, 0.0));
  CHECK(faster.settings == as_read);
  CHECK(must(faster.lost) ==
        view::LostCalibration{.left = must(core::Calibration::make(
                                  {.scale = 1.05, .offset = 0.0}))});
  // A shift in knots is told in the file's unit.
  const auto shifted = must(imported(wind, drawn_with(1.94384, 1.0)).lost);
  CHECK(shifted.left.scale() == 1.0);
  CHECK_THAT(shifted.left.offset(), WithinRel(1852.0 / 3600.0));
}

TEST_CASE("a factor that the series cannot have is lost",
          "[view][legacy_import]") {
  const auto gone = imported({level}, drawn_with(0.0, 1.0));
  CHECK(gone.settings == core::SeriesSettings::as_read(std::vector{level}));
  CHECK(must(gone.lost).fault == core::SettingsFault::scale_is_zero);
  const auto turned =
      imported({meta(core::Quantity::wind_direction, core::degree())},
               drawn_with(1.05, 0.0));
  CHECK(must(turned.lost).fault == core::SettingsFault::scale_of_direction);
}

TEST_CASE("the time shift is of the layer, but for a run",
          "[view][legacy_import]") {
  const view::LegacyDrawing later{.shift = 6h};
  CHECK(imported({level}, later).settings.later() == 6h);
  CHECK(imported({level}, later, true).settings.later() == 0h);
  // Also of a file whose factor is lost.
  view::LegacyDrawing nothing = drawn_with(0.0, 0.0);
  nothing.shift = 6h;
  CHECK(imported({level}, nothing).settings.later() == 6h);
}

TEST_CASE("the dates of a session are whole days", "[view][legacy_import]") {
  // The versions of v4 ended the last day at its start or just before its end.
  const auto last = GENERATE(0s, 23h + 59min + 59s);
  const auto range = view::days_of(
      {.first = sep5 + 0h, .last = sep5 + std::chrono::days{2} + last});
  CHECK((range ==
         core::TimeRange::make(sep5, sep5 + std::chrono::days{3}).value()));
}

// The session that v4's own tests read.
TEST_CASE("the layers of a real session", "[view][legacy_import]") {
  const std::string file =
      GENERATE("legacy_new_format.mvs", "legacy_old_format.mvs");
  CAPTURE(file);
  auto read =
      io::read_legacy_session(mov::test::fixture("io/session/" + file), {});
  REQUIRE(read.has_value());
  REQUIRE(read->value.rows.size() == 2);
  const auto row_at = [&](std::size_t k) {
    REQUIRE(read->value.rows[k].has_value());
    return view::import_row(*read->value.rows[k]);
  };
  const view::ImportedRow mllw = row_at(0);
  CHECK(mllw.looks.name == "MLLW");
  CHECK(mllw.drawn.shift == 6h);
  CHECK(must(mllw.drawn.calibration) ==
        must(core::Calibration::make({.scale = 3.28084, .offset = 2.0})));
  const view::ImportedRow msl = row_at(1);
  CHECK(msl.looks.name == "MSL");
  CHECK(msl.drawn.shift == 5h);

  // Of water levels in metres: metres raised by 2 ft, as v4 drew them in feet.
  const auto metres = imported({level}, mllw.drawn);
  CHECK_FALSE(first(metres).scale.has_value());
  CHECK_THAT(core::adjusted_value(1.0, level, first(metres)) / 0.3048,
             WithinRel(3.28084 + 2.0, 1e-6));
  CHECK(core::adjusted_value(1.0, level, first(imported({level}, msl.drawn))) ==
        4.0);
}
