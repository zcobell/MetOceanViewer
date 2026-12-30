// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// parse_imeds / read_imeds (docs/core-design.md section 5.2,
// docs/legacy-formats.md section 2). Fixtures: tests/fixtures/io/imeds/. The
// mllw_small and msl_small files are excerpts of
// MetOceanViewer/function_tests/ReadIMEDS/{mllw,msl}.imeds (mllw has no final
// newline, as the original); the [legacy] tests read the originals when the
// legacy tree is present.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/units.hpp"
#include "mov/io/imeds.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/test/time_zone.hpp"
#include "table_helpers.hpp"

namespace {

using mov::test::ScopedTimeZone;

namespace core = mov::core;
namespace io = mov::io;
namespace test = mov::test;
using io::ParseErrc;
using io::Warning;
using io::WarningCode;

std::string slurp(std::string_view name) {
  return test::read_bytes(test::fixture(std::format("io/imeds/{}", name)));
}

io::Read<io::ImedsFile> parse_fixture(std::string_view name) {
  auto parsed = test::parse_text(slurp(name));
  REQUIRE(parsed.has_value());
  return *std::move(parsed);
}

io::ParseError parse_error(std::string_view name) {
  return test::parse_error_of(slurp(name));
}

std::string id_of(const core::StationTable& t, std::size_t i) {
  return std::string{t.station(core::StationIndex{i}).id.view()};
}

std::string name_of(const core::StationTable& t, std::size_t i) {
  return std::string{t.station(core::StationIndex{i}).name.view()};
}

std::vector<std::optional<double>> nums(const core::StationTable& t,
                                        std::size_t i) {
  return test::numbers(t, i);
}

std::size_t rows_of(const core::StationTable& t, std::size_t i) {
  return t.times(core::StationIndex{i}).size();
}

void check_error(const io::ParseError& e, ParseErrc code, std::size_t line,
                 std::optional<std::size_t> column) {
  CHECK(e.code() == code);
  CHECK(e.line() == line);
  CHECK(e.column() == column);
}

}  // namespace

// ---- the legacy fixtures ----------------------------------------------------

TEST_CASE("mllw_small: two stations, header tokens, no final newline",
          "[io][imeds]") {
  const auto read = parse_fixture("mllw_small.imeds");
  const io::ImedsFile& file = read.value;
  CHECK(read.warnings.empty());
  CHECK(file.header.source == "NOAA");
  CHECK(file.header.time_zone == "UTC");
  CHECK(file.header.datum == core::VerticalDatum::mllw);
  CHECK(file.header.unit == std::nullopt);

  const core::StationTable& t = file.table;
  REQUIRE(t.size() == 2);
  REQUIRE(t.schema().size() == 1);
  CHECK(t.schema()[0].quantity() ==
        core::QuantityId{core::Quantity::water_level});
  CHECK(t.schema()[0].unit() == core::Unit{core::LengthUnit::meter});
  CHECK(t.schema()[0].datum() == core::VerticalDatum::mllw);
  CHECK(id_of(t, 0) == "NOAA_8413320");
  CHECK(id_of(t, 1) == "NOAA_8531680");
  CHECK(t.station(core::StationIndex{0}).location ==
        test::location(44.3917, -68.205));
  CHECK(t.station(core::StationIndex{1}).location ==
        test::location(40.4669, -74.0094));
  CHECK(t.station(core::StationIndex{0}).source == core::DataSource::user);
  CHECK(not t.station(core::StationIndex{0}).native.has_value());

  CHECK(rows_of(t, 0) == 8);
  CHECK(rows_of(t, 1) == 8);  // the last row has no newline after it
  CHECK(nums(t, 0).front() == 2.605);
  CHECK(nums(t, 0).back() == 3.113);
  CHECK(nums(t, 1).back() == 1.691);
  CHECK(t.times(core::StationIndex{0}).front() == test::utc(2015, 7, 1));
  CHECK(t.times(core::StationIndex{0})[1] == test::utc(2015, 7, 1, 0, 6));
  CHECK(t.times(core::StationIndex{1}).back() == test::utc(2015, 7, 1, 0, 42));
}

TEST_CASE("msl_small: another datum, station order differs, final newline",
          "[io][imeds]") {
  const auto read = parse_fixture("msl_small.imeds");
  const core::StationTable& t = read.value.table;
  CHECK(read.value.header.datum == core::VerticalDatum::msl);
  REQUIRE(t.size() == 2);
  CHECK(id_of(t, 0) == "NOAA_8534720");
  CHECK(id_of(t, 1) == "NOAA_8413320");
  CHECK(rows_of(t, 0) == 8);
  CHECK(rows_of(t, 1) == 8);
  CHECK(nums(t, 0).front() == 0.928);
}

namespace {

std::filesystem::path legacy_file(std::string_view name) {
  const std::filesystem::path repo =
      std::filesystem::path{mov::test::fixtures_dir}
          .parent_path()
          .parent_path();
  return repo / "MetOceanViewer" / "function_tests" / "ReadIMEDS" /
         std::string{name};
}

}  // namespace

TEST_CASE("the original legacy fixtures read with the counts v4 saw",
          "[io][imeds][legacy]") {
  const auto mllw_path = legacy_file("mllw.imeds");
  const auto msl_path = legacy_file("msl.imeds");
  if (not std::filesystem::exists(mllw_path) or
      not std::filesystem::exists(msl_path)) {
    SKIP("the legacy tree is not present");
  }
  const auto mllw = io::read_imeds(mllw_path, io::ReadContext{});
  REQUIRE(mllw.has_value());
  CHECK(mllw->warnings.empty());
  const core::StationTable& a = mllw->value.table;
  REQUIRE(a.size() == 2);
  CHECK(rows_of(a, 0) == 7681);
  CHECK(rows_of(a, 1) == 7681);
  CHECK(nums(a, 0).front() == 2.605);
  CHECK(nums(a, 0).back() == 0.735);
  CHECK(nums(a, 1).front() == 1.788);
  CHECK(nums(a, 1).back() == 1.705);  // the file's last line has no newline
  CHECK(a.times(core::StationIndex{0}).back() == test::utc(2015, 8, 2));

  const auto msl = io::read_imeds(msl_path, io::ReadContext{});
  REQUIRE(msl.has_value());
  CHECK(msl->warnings.empty());
  const core::StationTable& b = msl->value.table;
  REQUIRE(b.size() == 2);
  CHECK(id_of(b, 1) == "NOAA_8413320");
  CHECK(rows_of(b, 0) == 7681);
  CHECK(nums(b, 1).back() == -0.993);
}

// ---- the header
// ---------------------------------------------------------------

TEST_CASE("header tokens: source, zone, datum and a unit made of the rest",
          "[io][imeds][header]") {
  const auto read = parse_fixture("header_tokens.imeds");
  CHECK(read.warnings.empty());
  CHECK(read.value.header.source == "NOAA_CO-OPS");
  CHECK(read.value.header.time_zone == "UTC");
  CHECK(read.value.header.datum == core::VerticalDatum::navd88);
  CHECK(read.value.header.unit ==
        std::optional<core::Unit>{core::SpeedUnit::meter_per_second});
  CHECK(read.value.table.schema()[0].unit() == read.value.header.unit);
  CHECK(read.value.table.schema()[0].datum() == core::VerticalDatum::navd88);
}

TEST_CASE("a unit token becomes the column's unit", "[io][imeds][header]") {
  const auto read = parse_fixture("header_unit_ft.imeds");
  CHECK(read.warnings.empty());
  CHECK(read.value.header.unit ==
        std::optional<core::Unit>{core::LengthUnit::foot});
  CHECK(read.value.table.schema()[0].unit() == read.value.header.unit);
}

TEST_CASE("a time zone other than UTC is kept and reported",
          "[io][imeds][header]") {
  const auto read = parse_fixture("header_tz_cst.imeds");
  CHECK(read.value.header.time_zone == "CST");
  CHECK(read.warnings ==
        std::vector{
            Warning{.code = WarningCode::tz_assumed_utc, .subject = "CST"}});
  // Times are read as UTC all the same.
  CHECK(read.value.table.times(core::StationIndex{0}).front() ==
        test::utc(2020, 1, 1));
}

TEST_CASE("an unknown datum or an unrecognized unit is a warning",
          "[io][imeds][header]") {
  const auto datum = parse_fixture("header_datum_unknown.imeds");
  CHECK(datum.value.header.datum == std::nullopt);
  CHECK(datum.value.header.unit ==
        std::optional<core::Unit>{core::LengthUnit::foot});
  CHECK(datum.warnings ==
        std::vector{
            Warning{.code = WarningCode::datum_unknown, .subject = "LWI"}});

  const auto unit = parse_fixture("header_unit_odd.imeds");
  const std::optional<core::Unit> odd = unit.value.header.unit;
  CHECK((odd.has_value() and std::holds_alternative<core::OtherUnit>(*odd)));
  CHECK(unit.warnings ==
        std::vector{Warning{.code = WarningCode::unrecognized_unit,
                            .subject = "furlongs"}});
}

TEST_CASE("only the source is required in line 3", "[io][imeds][header]") {
  const auto read = parse_fixture("header_source_only.imeds");
  CHECK(read.value.header.source == "NOAA");
  CHECK(read.value.header.time_zone.empty());
  CHECK(read.value.header.datum == std::nullopt);
  CHECK(
      read.warnings ==
      std::vector{Warning{.code = WarningCode::tz_assumed_utc, .subject = ""}});
}

TEST_CASE("the datum 'none' and the unit 'unknown' are no datum and no unit",
          "[io][imeds][header]") {
  const auto read = parse_fixture("sentinels.imeds");  // none / unknown
  CHECK(read.value.header.source == "MetOceanViewer");
  CHECK(read.value.header.datum == std::nullopt);
  CHECK(read.value.header.unit == std::nullopt);
  CHECK(read.value.table.schema()[0].datum() == std::nullopt);
  CHECK(read.value.table.schema()[0].unit() == std::nullopt);
}

namespace {

constexpr std::string_view title{"% IMEDS generic format - Water Level"};
constexpr std::string_view columns{"% year month day hour min sec watlev(m)"};

core::SeriesMeta meta_of(std::string_view line1, std::string_view line2,
                         std::string_view line3 = "NOAA UTC MLLW") {
  const auto read =
      test::parse_text(std::format("{}\n{}\n{}\n", line1, line2, line3));
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  return read->value.table.schema()[0];
}

/// Whether the column is a water level, and its unit's symbol.
std::pair<bool, std::string> read_as(const core::SeriesMeta& meta) {
  const std::optional<core::Unit>& unit = meta.unit();
  const bool level =
      meta.quantity() == core::QuantityId{core::Quantity::water_level};
  CHECK((level or
         meta.quantity() == core::QuantityId{core::GenericQuantity::value()}));
  return {level, unit ? std::string{core::symbol(*unit)} : ""};
}

using ReadAs = std::pair<bool, std::string>;

}  // namespace

TEST_CASE("lines 1 and 2 name the quantity and the unit where they are plain",
          "[io][imeds][header]") {
  const ReadAs level{true, "m"};
  CHECK(read_as(meta_of(title, columns)) == level);
  // ADCIRC's own scripts have a space before the unit; case and the percent
  // sign mean nothing, and neither do the seconds.
  for (const std::string_view line :
       {"% year month day hour min sec watlev (m)",
        "%  YEAR month  day hour min sec\tWATLEV( m )",
        "year month day hour min watlev(m)",
        "% year month day hour min sec water_level(m)",
        "% year month day hour min sec value(m)"}) {
    CAPTURE(line);
    CHECK(read_as(meta_of(title, line)) == level);
  }
  CHECK(read_as(meta_of(title, "% year month day hour min sec watlev(ft)")) ==
        ReadAs{true, "ft"});
  // Either line alone.
  CHECK(read_as(meta_of("% IMEDS generic format", columns)) == level);
  CHECK(read_as(meta_of(title, "% year month day hour min sec value")) ==
        ReadAs{true, ""});
  CHECK(read_as(meta_of("imeds  generic format -  water  level",
                        "% year month day hour min sec watlev")) ==
        ReadAs{true, ""});
}

TEST_CASE("the header that MetOceanViewer writes says nothing in lines 1 and 2",
          "[io][imeds][header]") {
  CHECK(read_as(meta_of("% IMEDS generic format",
                        "% year month day hour min sec value")) ==
        ReadAs{false, ""});
}

TEST_CASE("a name that is not known names no quantity, and the unit stays",
          "[io][imeds][header]") {
  const ReadAs meters{false, "m"};
  for (const std::string_view line :
       {"% IMEDS generic format - Predicted Water Level",
        "% IMEDS generic format - Water Level - predicted",
        "% IMEDS generic format - Significant Wave Height",
        "% IMEDS generic format Water Level", "% IMEDS", "% Water Level",
        "tides of July", "%", ""}) {
    CAPTURE(line);
    CHECK(read_as(meta_of(line, columns)) == meters);
  }
  CHECK(read_as(meta_of(title, "% year month day hour min sec hs(m)")) ==
        meters);
  CHECK(read_as(meta_of("% IMEDS generic format",
                        "% year month day hour min sec hs(m)")) == meters);
}

TEST_CASE("a line 2 in any other form says nothing", "[io][imeds][header]") {
  for (const std::string_view line :
       {"% year month day hour min sec watlev(predicted)",
        "% year month day hour min sec watlev(furlongs)",
        "% year month day hour min sec watlev()",
        "% year month day hour min sec watlev(m", "% watlev(m)",
        "% year month day hour min sec watlev(m) quality",
        "% year month day hour min sec watlev quality(m)",
        "% year month day hour min sec watlev(m)(ft)",
        "% month day year hour min sec watlev(m)", "units are watlev(m)", "%",
        ""}) {
    CAPTURE(line);
    CHECK(read_as(meta_of(title, line)) == ReadAs{false, ""});
    CHECK(read_as(meta_of("% IMEDS generic format", line)) ==
          ReadAs{false, ""});
  }
  // The name and the unit contradict each other.
  CHECK(read_as(meta_of(title, "% year month day hour min sec watlev(m/s)")) ==
        ReadAs{false, ""});
  // Longer than any header.
  const std::string padding(5000, ' ');
  CHECK(read_as(meta_of(title, std::string{columns} + padding)) ==
        ReadAs{false, ""});
  CHECK(read_as(meta_of(std::string{title} + padding, columns)) ==
        ReadAs{false, "m"});
}

TEST_CASE("line 3 holds against lines 1 and 2", "[io][imeds][header]") {
  const auto read_with = [](std::string_view line3) {
    const auto read =
        test::parse_text(std::format("{}\n{}\n{}\n", title, columns, line3));
    REQUIRE(read.has_value());
    return *read;
  };
  const std::vector disagree{
      Warning{.code = WarningCode::header_units_disagree, .subject = "m"}};
  SECTION("the same unit, and none") {
    CHECK(read_as(meta_of(title, columns, "NOAA UTC MLLW m")) ==
          ReadAs{true, "m"});
    CHECK(read_as(meta_of(title, columns, "NOAA UTC MLLW unknown")) ==
          ReadAs{true, "m"});
  }
  SECTION("another unit of length") {
    const auto read = read_with("NOAA UTC MLLW ft");
    CHECK(read_as(read.value.table.schema()[0]) == ReadAs{true, "ft"});
    CHECK(read.warnings == disagree);
  }
  SECTION("a unit that no water level has") {
    const auto read = read_with("NOAA UTC none m s-1");
    CHECK(read_as(read.value.table.schema()[0]) == ReadAs{false, "m/s"});
    CHECK(read.warnings == disagree);
  }
  SECTION("the header says only what line 3 does") {
    const auto read = read_with("NOAA UTC MLLW");
    CHECK(read.value.header.unit == std::nullopt);
    CHECK(read.warnings.empty());
  }
}

TEST_CASE("the quantity in the source holds against lines 1 and 2",
          "[io][imeds][header]") {
  const auto quantity = [](std::string_view line3) {
    const core::SeriesMeta meta = meta_of(title, columns, line3);
    return core::QuantityId{meta.quantity()};
  };
  const core::QuantityId generic{core::GenericQuantity::value()};
  CHECK(quantity("MetOceanViewer_water_level_prediction UTC MLLW") ==
        core::QuantityId{core::Quantity::water_level_prediction});
  // It names one that cannot be: the file contradicts itself.
  CHECK(quantity("MetOceanViewer_tides UTC MLLW") == generic);
  CHECK(quantity("MetOceanViewer_wind_speed UTC MLLW") == generic);
  // It names none.
  CHECK(quantity("MetOceanViewer UTC MLLW") ==
        core::QuantityId{core::Quantity::water_level});
  // A unit that this quantity cannot have is not taken.
  const core::SeriesMeta wind =
      meta_of(title, columns, "MetOceanViewer_wind_speed UTC none");
  CHECK(wind.unit() == std::nullopt);
}

TEST_CASE("an empty input or too few header lines is an error",
          "[io][imeds][header]") {
  check_error(parse_error("empty.imeds"), ParseErrc::empty_input, 1,
              std::nullopt);
  check_error(parse_error("header_short.imeds"), ParseErrc::missing_header, 3,
              std::nullopt);
  check_error(parse_error("header_blank_source.imeds"),
              ParseErrc::missing_header, 3, std::nullopt);
  // The error names the first line that is missing.
  const auto one_line = test::parse_text("only one line\n");
  REQUIRE(not one_line.has_value());
  check_error(test::as_parse_error(one_line.error()), ParseErrc::missing_header,
              2, std::nullopt);
  const auto bom_only = test::parse_text("\xEF\xBB\xBF");
  REQUIRE(not bom_only.has_value());
  CHECK(test::as_parse_error(bom_only.error()).code() ==
        ParseErrc::empty_input);
}

TEST_CASE("a file with a header and no station is an empty table",
          "[io][imeds][header]") {
  const auto read = parse_fixture("header_only.imeds");
  CHECK(read.value.table.size() == 0);
  CHECK(read.value.table.schema().size() == 1);
  CHECK(read.warnings.empty());
}

// ---- row shapes -------------------------------------------------------------

TEST_CASE("a 6-word row has no seconds: the last word is the value (N3)",
          "[io][imeds][regression][N3]") {
  const auto read = parse_fixture("six_field.imeds");
  const core::StationTable& t = read.value.table;
  CHECK(read.warnings.empty());
  // v4 read 2015 07 01 00 00 2.605 as second 2 and the value 0.605.
  CHECK(nums(t, 0) == std::vector<std::optional<double>>{2.605, 3.0, -0.5});
  const auto times = t.times(core::StationIndex{0});
  CHECK(times[0] == test::utc(2015, 7, 1, 0, 0, 0));
  CHECK(times[1] == test::utc(2015, 7, 1, 0, 6, 0));
  CHECK(times[2] == test::utc(2015, 7, 1, 0, 12, 0));
}

TEST_CASE("6- and 7-word rows may be mixed, with a warning",
          "[io][imeds][regression][N3]") {
  const auto read = parse_fixture("mixed_fields.imeds");
  const core::StationTable& t = read.value.table;
  CHECK(nums(t, 0) == std::vector<std::optional<double>>{2.605, 3.5, 4.5});
  CHECK(t.times(core::StationIndex{0})[1] == test::utc(2015, 7, 1, 0, 6, 30));
  // 6 -> 7 -> 6 words: two switches in station M1.
  CHECK(read.warnings ==
        std::vector{Warning{.code = WarningCode::row_shape_changed,
                            .subject = "M1",
                            .count = 2}});
}

TEST_CASE("the row shape is a per-station fact", "[io][imeds]") {
  const auto read = parse_fixture("shape_per_station.imeds");
  CHECK(read.warnings.empty());  // P is all 6 words, Q all 7
  CHECK(read.value.table.size() == 2);
}

TEST_CASE("a 3-integer line after a row is a row cut short, not a station",
          "[io][imeds]") {
  // Mid-file and at the end of the file; the same rule.
  check_error(parse_error("truncated_row_mid.imeds"),
              ParseErrc::wrong_field_count, 6, 0);
  check_error(parse_error("truncated_row_eof.imeds"),
              ParseErrc::wrong_field_count, 6, 0);
  // Integer coordinates are fine where a station can start: after a station,
  // or at the first block.
  const auto read = parse_fixture("int_coordinates.imeds");
  REQUIRE(read.value.table.size() == 2);
  CHECK(id_of(read.value.table, 0) == "A");
  CHECK(read.value.table.station(core::StationIndex{1}).location ==
        test::location(3.0, 4.0));
}

TEST_CASE("a station without rows warns, mid-file and at the end",
          "[io][imeds]") {
  const auto mid = parse_fixture("empty_station.imeds");  // E1, E3 empty
  CHECK(mid.warnings ==
        std::vector{
            Warning{.code = WarningCode::empty_station, .subject = "E1"},
            Warning{.code = WarningCode::empty_station, .subject = "E3"}});
  const auto eof = parse_fixture("empty_station_eof.imeds");
  CHECK(eof.warnings == std::vector{Warning{.code = WarningCode::empty_station,
                                            .subject = "E2"}});
}

TEST_CASE("fractional seconds and trailing text are errors, not a value (N3)",
          "[io][imeds][regression][N3]") {
  // The 7th word is read as an integer second.
  check_error(parse_error("fractional_seconds.imeds"), ParseErrc::bad_integer,
              5, 17);
  // v4 accepted "... 2.6 abc": 8 words are neither a row nor a station.
  check_error(parse_error("trailing_garbage.imeds"),
              ParseErrc::wrong_field_count, 5, 0);
  check_error(parse_error("bad_number.imeds"), ParseErrc::bad_number, 5, 20);
}

TEST_CASE("other word counts are wrong_field_count", "[io][imeds]") {
  check_error(parse_error("two_token_line.imeds"), ParseErrc::wrong_field_count,
              4, 0);
  // Line 5 is a valid 6-word row; line 6 has 5 words.
  check_error(parse_error("wrong_field_count.imeds"),
              ParseErrc::wrong_field_count, 6, 0);
  check_error(parse_error("data_before_station.imeds"),
              ParseErrc::missing_header, 4, 0);
}

TEST_CASE("white space: tabs, CRLF, a byte order mark", "[io][imeds]") {
  const auto tabs = parse_fixture("tabs.imeds");
  CHECK(tabs.value.header.datum == core::VerticalDatum::msl);
  CHECK(tabs.value.header.unit ==
        std::optional<core::Unit>{core::LengthUnit::meter});
  CHECK(nums(tabs.value.table, 0) ==
        std::vector<std::optional<double>>{1.5, 1.75});

  const auto crlf = parse_fixture("crlf.imeds");
  CHECK(crlf.warnings.empty());
  CHECK(id_of(crlf.value.table, 0) == "C1");  // no CR stuck to the name
  CHECK(nums(crlf.value.table, 0) ==
        std::vector<std::optional<double>>{1.5, 1.75});

  const auto last = parse_fixture("minimal_crlf_no_final_newline.imeds");
  CHECK(nums(last.value.table, 0) == std::vector<std::optional<double>>{1.0});

  const auto bom = parse_fixture("bom.imeds");
  CHECK(bom.value.header.source == "MetOceanViewer");
  CHECK(nums(bom.value.table, 0) == std::vector<std::optional<double>>{1.5});
}

TEST_CASE("times are UTC whatever the TZ environment says", "[io][imeds][tz]") {
  const std::string text = slurp("header_tz_cst.imeds");  // zone token CST
  for (const char* zone :
       {"UTC", "America/Chicago", "Asia/Kolkata", "Pacific/Auckland"}) {
    const ScopedTimeZone scoped{zone};
    INFO("TZ=" << zone);
    const auto read = test::parse_text(text);
    REQUIRE(read.has_value());
    CHECK(read->value.table.times(core::StationIndex{0}).front() ==
          test::utc(2020, 1, 1));
    const auto written = io::format_imeds(read->value.table);
    REQUIRE(written.has_value());
    CHECK(written->value.contains("\n2020 01 01 00 00 00 "));
  }
}

TEST_CASE("blank lines after the header are skipped (N13)",
          "[io][imeds][regression][N13]") {
  const auto read = parse_fixture("blank_line.imeds");
  const core::StationTable& t = read.value.table;
  CHECK(read.warnings.empty());
  REQUIRE(t.size() == 2);
  CHECK(nums(t, 0) == std::vector<std::optional<double>>{1.0, 2.0});
  CHECK(nums(t, 1) == std::vector<std::optional<double>>{3.0});
}

// v4 marked every station but CRMS "null" (isNull defaulted to true), so
// the data bounds skipped them. Emptiness is derived from the samples here.
TEST_CASE("whether a station has data is a fact of its samples (N17)",
          "[io][imeds][regression][N17]") {
  const auto read = parse_fixture("empty_station.imeds");
  const core::StationTable& t = read.value.table;
  REQUIRE(t.size() == 3);
  CHECK(t.times(core::StationIndex{0}).empty());
  CHECK(not t.times(core::StationIndex{1}).empty());
  CHECK(t.times(core::StationIndex{2}).empty());
  CHECK(t.total_samples() == 1);
}

// ---- dates and coordinates
// -----------------------------------------------------

TEST_CASE("an impossible date or time is bad_date at its word", "[io][imeds]") {
  check_error(parse_error("bad_date.imeds"), ParseErrc::bad_date, 6, 5);
  check_error(parse_error("bad_day.imeds"), ParseErrc::bad_date, 5, 8);
  check_error(parse_error("hour_24.imeds"), ParseErrc::bad_date, 5, 11);
  check_error(parse_error("year_10000.imeds"), ParseErrc::bad_date, 5, 0);
}

TEST_CASE("minutes, seconds and numbers of a row are checked one by one",
          "[io][imeds]") {
  const auto row_error = [](std::string_view row) {
    const std::string text =
        "a\nb\nNOAA UTC MSL\nS 1.0 2.0\n" + std::string{row} + "\n";
    return test::parse_error_of(text);
  };
  check_error(row_error("2020 01 01 00 60 00 1.0"), ParseErrc::bad_date, 5, 14);
  check_error(row_error("2020 01 01 00 00 60 1.0"), ParseErrc::bad_date, 5, 17);
  check_error(row_error("2020 01 01 00 -1 00 1.0"), ParseErrc::bad_date, 5, 14);
  check_error(row_error("2020 00 01 00 00 00 1.0"), ParseErrc::bad_date, 5, 5);
  check_error(row_error("2020 01 00 00 00 00 1.0"), ParseErrc::bad_date, 5, 8);
  check_error(row_error("2020 01 32 00 00 00 1.0"), ParseErrc::bad_date, 5, 8);
  check_error(row_error("-1 01 01 00 00 00 1.0"), ParseErrc::bad_date, 5, 0);
  check_error(row_error("2020 jan 01 00 00 00 1.0"), ParseErrc::bad_integer, 5,
              5);
  check_error(row_error("2020 01 01 99999999999 00 00 1.0"),
              ParseErrc::out_of_range, 5, 11);
}

TEST_CASE("a latitude or longitude that is not a number is an error",
          "[io][imeds]") {
  const auto station_error = [](std::string_view station) {
    const std::string text =
        "a\nb\nNOAA UTC MSL\n" + std::string{station} + "\n";
    return test::parse_error_of(text);
  };
  check_error(station_error("S north 2.0"), ParseErrc::bad_number, 4, 2);
  check_error(station_error("S 1.0 west"), ParseErrc::bad_number, 4, 6);
  check_error(station_error("S 1e999 2.0"), ParseErrc::out_of_range, 4, 2);
  check_error(station_error("S nan 2.0"), ParseErrc::bad_number, 4, 2);
}

TEST_CASE("February 29 exists in a leap year", "[io][imeds]") {
  const std::string text =
      "a\nb\nNOAA UTC MSL\nS 1.0 2.0\n2024 02 29 23 59 59 1.0\n";
  const auto read = test::parse_text(text);
  REQUIRE(read.has_value());
  CHECK(read->value.table.times(core::StationIndex{0}).front() ==
        test::utc(2024, 2, 29, 23, 59, 59));
}

TEST_CASE("coordinates are latitude then longitude, checked by Location",
          "[io][imeds]") {
  check_error(parse_error("bad_latitude.imeds"), ParseErrc::out_of_range, 4, 6);
  check_error(parse_error("bad_longitude.imeds"), ParseErrc::out_of_range, 4,
              14);
  const auto wrapped = parse_fixture("longitude_360.imeds");
  CHECK(wrapped.value.table.station(core::StationIndex{0}).location ==
        test::location(30.0, -90.0));
}

TEST_CASE("a value that is not a number or does not fit is an error",
          "[io][imeds]") {
  check_error(parse_error("value_overflow.imeds"), ParseErrc::out_of_range, 5,
              20);
  check_error(parse_error("bad_number.imeds"), ParseErrc::bad_number, 5, 20);
}

TEST_CASE("NaN, Inf and Fortran stars are Missing with a count",
          "[io][imeds]") {
  for (const std::string_view name : {"nan_value.imeds", "nonfinite.imeds"}) {
    CAPTURE(name);
    const auto read = parse_fixture(name);
    const auto values = nums(read.value.table, 0);
    const std::size_t missing = name == "nan_value.imeds" ? 1 : 6;
    const auto found = std::ranges::count(values, std::optional<double>{});
    CHECK(std::cmp_equal(found, missing));
    CHECK(read.warnings ==
          std::vector{Warning{.code = WarningCode::nonfinite_masked,
                              .subject = "",
                              .count = missing}});
    CHECK(
        read.value.table.column(core::StationIndex{0}, core::ColumnIndex{0})[0]
            .is_missing());
  }
  // The one value of nonfinite.imeds survives.
  CHECK(nums(parse_fixture("nonfinite.imeds").value.table, 0)[5] == 1.5);
}

// ---- sentinels --------------------------------------------------------------

TEST_CASE("only the exact legacy sentinels are Missing, with a count",
          "[io][imeds][regression][C9][N18]") {
  const auto read = parse_fixture("sentinels.imeds");
  const std::vector<std::optional<double>> expected{
      std::nullopt,  // -99999
      std::nullopt,  // -9999
      std::nullopt,  // -DBL_MAX
      std::nullopt,  // -1.7977e+308 (what v4 printed for its null)
      -99998.9,      // a value, not a fill
      -999.0,        // a value: the D16 dry rule is not an IMEDS rule
      -9999.5,       // a value
      std::nullopt,  // -99999.0
      1.25};
  CHECK(nums(read.value.table, 0) == expected);
  CHECK(read.warnings ==
        std::vector{Warning{.code = WarningCode::legacy_sentinel_masked,
                            .subject = "",
                            .count = 5}});
  // The masked rows stay in the table, as Missing, not Dry.
  CHECK(read.value.table.total_samples() == 9);
  CHECK(read.value.table.column(core::StationIndex{0}, core::ColumnIndex{0})[0]
            .is_missing());
}

// ---- order, duplicates, names
// -----------------------------------------------------

TEST_CASE(
    "unsorted rows are sorted and duplicate times collapse, with warnings",
    "[io][imeds]") {
  const auto read = parse_fixture("unsorted.imeds");
  const core::StationTable& t = read.value.table;
  CHECK(nums(t, 0) == std::vector<std::optional<double>>{1.0, 2.0, 3.0, 4.0});
  CHECK(t.times(core::StationIndex{0})[0] == test::utc(2020, 1, 1, 0, 0));
  CHECK(t.times(core::StationIndex{0})[3] == test::utc(2020, 1, 1, 0, 18));
  CHECK(read.warnings ==
        std::vector{Warning{.code = WarningCode::times_reordered,
                            .subject = "U1",
                            .count = 1},
                    Warning{.code = WarningCode::duplicate_times_dropped,
                            .subject = "U1",
                            .count = 2},
                    Warning{.code = WarningCode::conflicting_duplicate_times,
                            .subject = "U1",
                            .count = 1}});
}

TEST_CASE("equal station names get #n suffixes in the id, with a warning",
          "[io][imeds]") {
  const auto read = parse_fixture("duplicate_stations.imeds");
  const core::StationTable& t = read.value.table;
  REQUIRE(t.size() == 5);
  CHECK(id_of(t, 0) == "A");
  CHECK(id_of(t, 1) == "B");
  CHECK(id_of(t, 2) == "A#2");
  CHECK(id_of(t, 3) == "A#3");
  CHECK(id_of(t, 4) == "A#2#2");  // a station really called A#2
  for (std::size_t i = 0; i < t.size(); ++i) {
    CHECK(name_of(t, i) == (i == 1 ? "B" : (i == 4 ? "A#2" : "A")));
  }
  CHECK(nums(t, 3) == std::vector<std::optional<double>>{4.0});
  CHECK(read.warnings ==
        std::vector{Warning{.code = WarningCode::duplicate_station_id_renamed,
                            .subject = "A",
                            .count = 2},
                    Warning{.code = WarningCode::duplicate_station_id_renamed,
                            .subject = "A#2",
                            .count = 1}});
}

TEST_CASE("names: UTF-8 is kept, bytes that are not UTF-8 and NUL are replaced",
          "[io][imeds]") {
  const auto utf8 = parse_fixture("utf8_name.imeds");
  CHECK(id_of(utf8.value.table, 0) ==
        "Ba\xC3\xAD"
        "a_Gal\xC3\xA1pagos");
  CHECK(utf8.warnings.empty());

  const auto bad = parse_fixture("bad_utf8_name.imeds");
  CHECK(id_of(bad.value.table, 0) == "Bad\xEF\xBF\xBD\xEF\xBF\xBDName");
  CHECK(bad.warnings ==
        std::vector{Warning{.code = WarningCode::invalid_utf8_replaced,
                            .subject = "",
                            .count = 1}});

  const auto nul = parse_fixture("nul_name.imeds");
  CHECK(id_of(nul.value.table, 0) == "Nul\xEF\xBF\xBDName");
  CHECK(nul.warnings.size() == 1);
}

// ---- read_imeds
// -----------------------------------------------------------------------

TEST_CASE("read_imeds reads a file like parse_imeds", "[io][imeds]") {
  const auto path = test::fixture("io/imeds/mllw_small.imeds");
  const auto file = io::read_imeds(path, io::ReadContext{});
  REQUIRE(file.has_value());
  const auto text = test::parse_text(slurp("mllw_small.imeds"));
  REQUIRE(text.has_value());
  CHECK(file->value == text->value);
  CHECK(file->warnings == text->warnings);
}

TEST_CASE(
    "read_imeds on a missing path or a directory is an error, not an "
    "empty table",
    "[io][imeds][regression][B3]") {
  const test::ScratchDir dir;
  const auto missing = io::read_imeds(dir / "nope.imeds", io::ReadContext{});
  REQUIRE(not missing.has_value());
  const auto* file_error = std::get_if<io::FileError>(&missing.error());
  REQUIRE(file_error != nullptr);
  CHECK(file_error->op == io::FileOp::open);
  CHECK(file_error->ec == std::errc::no_such_file_or_directory);

  const auto folder = io::read_imeds(dir.path(), io::ReadContext{});
  REQUIRE(not folder.has_value());
  CHECK(std::holds_alternative<io::FileError>(folder.error()));
}

TEST_CASE(
    "read_imeds reads a file the user cannot write (v4 returned no "
    "stations)",
    "[io][imeds][regression][B3]") {
  const test::ScratchDir dir;
  const auto copy = dir / "readonly.imeds";
  test::write_bytes(copy, slurp("mllw_small.imeds"));
  std::filesystem::permissions(
      copy,
      std::filesystem::perms::owner_read | std::filesystem::perms::group_read,
      std::filesystem::perm_options::replace);
  // The premise of the bug: opening for write must fail. A superuser can.
  if (std::ofstream{copy, std::ios::app | std::ios::binary}.is_open()) {
    SKIP("the process can write a 0444 file (running as root)");
  }
  const auto read = io::read_imeds(copy, io::ReadContext{});
  REQUIRE(read.has_value());
  CHECK(read->value.table.size() == 2);
}

TEST_CASE("read_imeds reports a parse error as io::Error", "[io][imeds]") {
  const auto read = io::read_imeds(test::fixture("io/imeds/bad_date.imeds"),
                                   io::ReadContext{});
  REQUIRE(not read.has_value());
  CHECK(test::as_parse_error(read.error()).code() == ParseErrc::bad_date);
}

TEST_CASE("the limits are enforced by the parser: too_large", "[io][imeds]") {
  const std::string text = slurp("mllw_small.imeds");  // 2 stations, 16 rows
  // Elements are samples plus 16 per station: 8 rows and a station is 24, the
  // second station 40, its first row 41.
  io::ReadContext few_elements;
  few_elements.limits.max_elements = 40;
  const io::ParseError rows = test::parse_error_of(text, few_elements);
  check_error(rows, ParseErrc::too_large, 14, std::nullopt);
  CHECK(rows.context() == "41 elements, limit 40");
  few_elements.limits.max_elements = 39;  // the second station itself
  check_error(test::parse_error_of(text, few_elements), ParseErrc::too_large,
              13, std::nullopt);
  few_elements.limits.max_elements = 48;  // exactly what the file holds
  CHECK(test::parse_text(text, few_elements).has_value());

  io::ReadContext few_bytes;
  few_bytes.limits.max_text_bytes = 100;
  const io::ParseError bytes = test::parse_error_of(text, few_bytes);
  check_error(bytes, ParseErrc::too_large, 1, std::nullopt);
  CHECK(bytes.context() == "865 bytes, limit 100");
}

TEST_CASE("stations are charged against the element limit", "[io][imeds]") {
  // 200 stations and no rows: a file of nothing but station lines.
  std::string text = "a\nb\nNOAA UTC MSL\n";
  for (int i = 0; i < 200; ++i) {
    text += std::format("S{} 1.0 2.0\n", i);
  }
  io::ReadContext limited;
  limited.limits.max_elements = 100 * 16;
  const io::ParseError e = test::parse_error_of(text, limited);
  check_error(e, ParseErrc::too_large, 3 + 101, std::nullopt);
  limited.limits.max_elements = 200 * 16;
  CHECK(test::parse_text(text, limited).has_value());
}

TEST_CASE(
    "read_imeds: the byte limit is the file's, the element limit the "
    "parser's",
    "[io][imeds]") {
  const auto path = test::fixture("io/imeds/mllw_small.imeds");
  io::ReadContext few_bytes;
  few_bytes.limits.max_text_bytes = 100;
  const auto bytes = io::read_imeds(path, few_bytes);
  REQUIRE(not bytes.has_value());
  const auto* too_big = std::get_if<io::FileError>(&bytes.error());
  REQUIRE(too_big != nullptr);
  CHECK(too_big->op == io::FileOp::size);
  CHECK(too_big->ec == std::errc::file_too_large);

  io::ReadContext few_samples;
  few_samples.limits.max_elements = 3;
  const auto samples = io::read_imeds(path, few_samples);
  REQUIRE(not samples.has_value());
  CHECK(test::as_parse_error(samples.error()).code() == ParseErrc::too_large);
}

TEST_CASE("a v4 header may give the unit where the datum goes",
          "[io][imeds][header]") {
  const auto read = parse_fixture("header_unit_no_datum.imeds");  // NOAA UTC ft
  CHECK(read.warnings.empty());
  CHECK(read.value.header.datum == std::nullopt);
  CHECK(read.value.header.unit ==
        std::optional<core::Unit>{core::LengthUnit::foot});
  // A third word that is neither a datum nor a unit of a family is a datum
  // we do not know.
  const auto lwi = test::parse_text("a\nb\nNOAA UTC LWI\nS 1 2\n");
  REQUIRE(lwi.has_value());
  CHECK(lwi->value.header.unit == std::nullopt);
  CHECK(
      lwi->warnings ==
      std::vector{Warning{.code = WarningCode::datum_unknown, .subject = "LWI"},
                  Warning{.code = WarningCode::empty_station, .subject = "S"}});
  // With a fourth word the third is the datum, known or not.
  const auto both = test::parse_text("a\nb\nNOAA UTC ft m\nS 1 2\n");
  REQUIRE(both.has_value());
  CHECK(both->warnings.front() ==
        Warning{.code = WarningCode::datum_unknown, .subject = "ft"});
  CHECK(both->value.header.unit ==
        std::optional<core::Unit>{core::LengthUnit::meter});
}

TEST_CASE("warning subjects are as short as an error's context",
          "[io][imeds]") {
  const std::string name(500, 'n');
  const std::string text = "a\nb\nNOAA UTC MSL\n" + name + " 1 2\n" +
                           "2020 01 01 00 06 00 1.0\n" +
                           "2020 01 01 00 00 00 2.0\n" + name + " 3 4\n";
  const auto read = test::parse_text(text);
  REQUIRE(read.has_value());
  REQUIRE(read->warnings.size() == 3);  // reordered, renamed, empty station
  for (const Warning& w : read->warnings) {
    CHECK(w.subject.size() <= io::ParseError::max_context_bytes);
  }
  CHECK(id_of(read->value.table, 1) == name + "#2");  // the id is whole
}

TEST_CASE("stopping is also polled while the table is assembled",
          "[io][imeds]") {
  std::string text = "a\nb\nNOAA UTC MSL\n";
  for (int i = 0; i < 3000; ++i) {  // fewer lines than the line poll interval
    text += std::format("S{} 1.0 2.0\n", i);
  }
  int asked = 0;
  const io::ReadContext later{
      .limits = {}, .stop = io::StopToken{[&asked] { return ++asked > 1; }}};
  const auto read = test::parse_text(text, later);
  REQUIRE(not read.has_value());
  CHECK(std::holds_alternative<io::Cancelled>(read.error()));
  CHECK(asked == 2);  // before parsing, then at the first station of assembly
}

TEST_CASE("a header line is bounded", "[io][imeds]") {
  const std::string long_line(5000, 'x');
  const std::string text = "a\nb\n" + long_line + " UTC MSL\nS 1 2\n";
  const io::ParseError e = test::parse_error_of(text);
  check_error(e, ParseErrc::too_large, 3, std::nullopt);
  // Just under the bound is a header whose warning subjects stay short.
  const std::string zone(2000, 'z');
  const auto ok = test::parse_text("a\nb\nNOAA " + zone + " " + zone + "\n");
  REQUIRE(ok.has_value());
  CHECK(ok->value.header.time_zone == zone);  // kept whole, within the bound
  REQUIRE(ok->warnings.size() == 2);          // zone and datum
  for (const io::Warning& w : ok->warnings) {
    CHECK(w.subject.size() <= io::ParseError::max_context_bytes);
  }
}

TEST_CASE("read_imeds stops when asked", "[io][imeds]") {
  const auto path = test::fixture("io/imeds/mllw_small.imeds");
  const io::ReadContext stopped{.limits = {},
                                .stop = io::StopToken{[] { return true; }}};
  const auto at_once = io::read_imeds(path, stopped);
  REQUIRE(not at_once.has_value());
  CHECK(std::holds_alternative<io::Cancelled>(at_once.error()));

  // A long file is polled while it is parsed: the first question (before the
  // file is read) gets "no", the next one "yes".
  std::string text = "a\nb\nNOAA UTC MSL\nS 1.0 2.0\n";
  for (int i = 0; i < 5000; ++i) {
    text += std::format("2020 01 01 {:02} {:02} {:02} 1.0\n", i / 3600 % 24,
                        i / 60 % 60, i % 60);
  }
  const test::ScratchDir dir;
  test::write_bytes(dir / "long.imeds", text);
  int asked = 0;
  const io::ReadContext later{
      .limits = {}, .stop = io::StopToken{[&asked] { return ++asked > 1; }}};
  const auto mid = io::read_imeds(dir / "long.imeds", later);
  REQUIRE(not mid.has_value());
  CHECK(std::holds_alternative<io::Cancelled>(mid.error()));
  CHECK(asked == 2);

  const io::ReadContext never{};
  CHECK(io::read_imeds(dir / "long.imeds", never).has_value());
}

TEST_CASE("a header line 3 that begins with a percent sign",
          "[io][imeds][header][regression]") {
  // ADCIRCModules (Hmdf::writeImeds) puts the comment mark of the first two
  // lines on the third as well.
  const auto read = test::parse_text(
      "% IMEDS generic format\n% year month day hour min sec value\n"
      "% ADCIRCModules UTC NAVD88 ft\nS_1   30.0000000000   -90.0000000000\n"
      "2020 04 28 00 00 00 1.250000e+00\n");
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  CHECK(read->value.header.source == "ADCIRCModules");
  CHECK(read->value.header.time_zone == "UTC");
  CHECK(read->value.header.datum == core::VerticalDatum::navd88);
  CHECK(read->value.header.unit ==
        std::optional<core::Unit>{core::LengthUnit::foot});
  // Without the blank; and a mark alone is the source, as any word is.
  const auto tight = test::parse_text("a\nb\n%NOAA UTC MLLW\nS 1 2\n");
  REQUIRE(tight.has_value());
  CHECK(tight->value.header.source == "NOAA");
  const auto alone = test::parse_text("a\nb\n%\nS 1 2\n");
  REQUIRE(alone.has_value());
  CHECK(alone->value.header.source == "%");
}

TEST_CASE("ADCIRCModules' print of its null value is Missing",
          "[io][imeds][regression]") {
  // -DBL_MAX as %10.6e: a finite number, and not the one it stands for.
  const auto read = test::parse_text(
      "a\nb\n% ADCIRCModules UTC none m\nS 1 2\n"
      "2020 04 28 00 00 00 -1.797693e+308\n2020 04 28 01 00 00 1.0\n");
  REQUIRE(read.has_value());
  CHECK(nums(read->value.table, 0) ==
        std::vector<std::optional<double>>{std::nullopt, 1.0});
}
