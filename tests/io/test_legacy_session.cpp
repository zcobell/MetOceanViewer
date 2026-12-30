// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// read_legacy_session on what v4 wrote: its two test sessions, the files of
// tools/make_legacy_sessions.py, and each variable, version and kind.

#include <netcdf.h>

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "legacy_session_fixtures.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/io/read.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/scratch_dir.hpp"
#include "nc_test_helpers.hpp"

namespace {

namespace io = mov::io;
using io::LegacyColor;
using io::LegacyDateRange;
using io::LegacyFileKind;
using io::LegacyKindHint;
using io::LegacyNotImported;
using io::LegacyRow;
using io::LegacySession;
using io::LegacySetting;
using io::UnusableSetting;
using mov::core::Calibration;
using mov::core::Epsg;
using mov::core::Time;
using mov::test::must;
using mov::test::ScratchDir;
using mov::test::nc::value_of;
using mov::test::ncgen::SessionNc;
using namespace std::chrono_literals;

Time at(std::string_view text) {
  return value_of(mov::core::parse_utc_datetime(text));
}

io::Read<LegacySession> read(const std::filesystem::path& path) {
  return value_of(io::read_legacy_session(path, {}));
}

// Writes `session` and reads it back.
io::Read<LegacySession> round_trip(const SessionNc& session) {
  const ScratchDir dir;
  make_session_nc(dir / "s.mvs", session);
  return read(dir / "s.mvs");
}

LegacyRow row_of(const LegacySession& session, std::size_t row = 0) {
  return value_of(session.rows.at(row));
}

LegacyRow only_row(const SessionNc& session) {
  return row_of(round_trip(session).value);
}

std::filesystem::path place(const LegacyRow& row) {
  const auto* file = std::get_if<io::OpenableFile>(&row.file.location);
  if (file == nullptr) {
    throw std::logic_error{"not a file that may be opened"};
  }
  return file->path;
}

Calibration calibration(double scale, double offset) {
  return must(Calibration::make({.scale = scale, .offset = offset}));
}

}  // namespace

TEST_CASE("legacy session: v4's own test files (B22)",
          "[io][legacy_session][regression][B20][B22]") {
  struct File {
    std::string name;
    bool second_shown;
  };
  // The old layout has no check boxes: every row is shown. Neither has
  // timeseries_epsg, _dflowvar, _layer or _linestyle, without which v4 did not
  // open them (B20, B22).
  const auto file =
      GENERATE(File{.name = "legacy_new_format.mvs", .second_shown = false},
               File{.name = "legacy_old_format.mvs", .second_shown = true});
  INFO(file.name);
  const auto path = mov::test::fixture("io/session/" + file.name);
  const auto got = read(path);
  CHECK(got.warnings.empty());
  const LegacySession& session = got.value;
  // Its dates are stored, and "use all data" was on.
  CHECK(session.dates == std::nullopt);
  CHECK(session.not_imported == LegacyNotImported{.title = true,
                                                  .axis_labels = true,
                                                  .y_range = false});

  const auto expected = [&](const std::string& data, std::string name,
                            LegacyColor color, std::string_view start,
                            Calibration values, std::chrono::hours shift,
                            bool shown) {
    return LegacyRow{
        .file = {.stored = "../ReadIMEDS/" + data,
                 .file_name = data,
                 .location =
                     io::OpenableFile{.path = path.parent_path().parent_path() /
                                              "ReadIMEDS" / data}},
        .name = std::move(name),
        .color = color,
        .kind = LegacyKindHint{LegacyFileKind::imeds},
        .cold_start = at(start),
        .station_file = std::nullopt,
        .crs = std::nullopt,
        .calibration = values,
        .time_shift = shift,
        .shown = shown,
        .line_style = std::nullopt,
        .dflow = std::nullopt,
        .unusable = {}};
  };
  REQUIRE(session.rows.size() == 2);
  CHECK(row_of(session, 0) ==
        expected("mllw.imeds", "MLLW", {.red = 0, .green = 255, .blue = 0},
                 "2015-08-02 00:15:32", calibration(3.28084, 2), 6h, true));
  CHECK(row_of(session, 1) == expected("msl.imeds", "MSL",
                                       {.red = 255, .green = 0, .blue = 0},
                                       "2015-08-02 00:15:59", calibration(1, 3),
                                       5h, file.second_shown));
}

TEST_CASE("legacy session: the made-up files", "[io][legacy_session]") {
  const auto session_of = [](const std::string& name) {
    auto got = read(mov::test::fixture("io/session/" + name));
    CHECK(got.warnings.empty());
    return std::move(got.value);
  };
  SECTION("version 4.5 on Windows") {
    using enum LegacyFileKind;
    const LegacySession session = session_of("made_up_v4_5.mvs");
    // Its last day ends as it begins.
    CHECK(session.dates == LegacyDateRange{.first = at("2012-08-26 00:00:00"),
                                           .last = at("2012-08-31 00:00:00")});
    CHECK(session.not_imported == LegacyNotImported{.title = true,
                                                    .axis_labels = true,
                                                    .y_range = true});
    REQUIRE(session.rows.size() == 5);
    const std::array kinds{adcirc_netcdf, dflow_netcdf, station_netcdf,
                           adcirc_ascii, imeds};
    for (std::size_t i = 0; i < kinds.size(); ++i) {
      INFO(i);
      CHECK(
          must(row_of(session, i).kind).allows(io::file_type_of(kinds.at(i))));
      CHECK(row_of(session, i).unusable.empty());
    }
    const LegacyRow run = row_of(session, 0);
    CHECK(run.time_shift == -5h);
    // Its second row is dashed, and its third has no line.
    CHECK(run.line_style == io::LineStyle::solid);
    CHECK(row_of(session, 1).line_style == io::LineStyle::long_dashes);
    CHECK(row_of(session, 2).line_style == io::LineStyle::solid);
    CHECK(run.calibration == calibration(3.28084, 0.5));
    CHECK(run.cold_start == at("2012-08-20 00:00:00"));
    CHECK(row_of(session, 1).dflow ==
          io::LegacyDflowChoice{.variable = "waterlevel", .layer = 3});
    CHECK(row_of(session, 2).file.file_name == "stations.nc");
    CHECK(must(row_of(session, 3).station_file).file_name == "stations.csv");
    const LegacyRow marks = row_of(session, 4);
    CHECK(marks.name == "K\xc3\xbcste");
    CHECK(not marks.shown);
    CHECK(std::get<io::NetworkFile>(marks.file.location).server == "server");
  }
  SECTION("version 3.0.2, whose 3 was IMEDS") {
    const LegacySession session = session_of("made_up_v3_0_2.mvs");
    CHECK(must(row_of(session).kind).allows(io::FileType::imeds));
    CHECK(session.dates == LegacyDateRange{.first = at("2012-08-26 00:00:00"),
                                           .last = at("2012-08-31 23:59:59")});
  }
  SECTION("a save cut off after its first row") {
    const LegacySession session = session_of("made_up_cut_off.mvs");
    REQUIRE(session.rows.size() == 2);
    CHECK(row_of(session, 0).name == "A");
    REQUIRE(not session.rows.at(1).has_value());
    CHECK(session.rows.at(1).error() ==
          io::RowFault{
              .why = io::LegacyPathFault::empty, .found = "", .name = ""});
  }
}

TEST_CASE("legacy session: every setting of v4's last version",
          "[io][legacy_session]") {
  SessionNc session;
  session.files = {"his.nc"};
  session.names = {"K\xc3\xbcste"};
  session.kinds = {1};
  session.x_shifts = {-5.5};
  session.y_shifts = {-0.25};
  session.multipliers = {3.28084};
  session.shown = {0};
  session.epsg = {26915};
  session.dflow_variables = {"waterlevel"};
  session.layers = {3};
  session.line_styles = {4};
  session.auto_days = 0;
  session.auto_y = 0;
  const auto got = round_trip(session);
  CHECK(got.warnings.empty());
  CHECK(got.value.dates == LegacyDateRange{.first = at("2012-08-20 00:00:00"),
                                           .last = at("2012-08-31 00:00:00")});
  CHECK(got.value.not_imported ==
        LegacyNotImported{.title = true, .axis_labels = true, .y_range = true});
  const LegacyRow row = row_of(got.value);
  CHECK(row.name == "K\xc3\xbcste");
  CHECK(row.color == LegacyColor{.red = 0x0a, .green = 0x64, .blue = 0xff});
  CHECK(row.kind == LegacyKindHint{LegacyFileKind::dflow_netcdf});
  CHECK(row.cold_start == at("2012-08-20 00:00:00"));
  CHECK(row.crs == value_of(Epsg::make(26915)));
  CHECK(row.calibration == calibration(3.28084, -0.25));
  CHECK(row.time_shift == -(5h + 30min));
  CHECK(not row.shown);
  CHECK(row.line_style == io::LineStyle::dotted);
  CHECK(row.dflow ==
        io::LegacyDflowChoice{.variable = "waterlevel", .layer = 3});
  CHECK(row.unusable.empty());
}

TEST_CASE("legacy session: a version that did not know a setting",
          "[io][legacy_session][regression][B20]") {
  SECTION("each variable absent in turn is no warning and no other setting") {
    // What a row without the variable has instead of what it has with it.
    using Lose = void (*)(LegacyRow&);
    const std::map<std::string, Lose, std::less<>> lost{
        {"colors", [](LegacyRow& row) { row.color.reset(); }},
        {"names", [](LegacyRow& row) { row.name.clear(); }},
        {"filetype", [](LegacyRow& row) { row.kind.reset(); }},
        {"coldstartdate", [](LegacyRow& row) { row.cold_start.reset(); }},
        {"xshift", [](LegacyRow& row) { row.time_shift.reset(); }},
        {"linestyle", [](LegacyRow& row) { row.line_style.reset(); }},
        {"epsg", [](LegacyRow& row) { row.crs.reset(); }}};
    const LegacyRow whole = only_row({});
    for (const std::string& name :
         mov::test::ncgen::optional_session_variables()) {
      INFO(name);
      SessionNc session;
      session.without = {name};
      const auto got = round_trip(session);
      CHECK(got.warnings.empty());
      LegacyRow expected = whole;
      if (const auto it = lost.find(name); it != lost.end()) {
        it->second(expected);
      }
      // Of the others the row has what it had: v4's default is no value of the
      // file's, and half a calibration is one.
      LegacyRow row = row_of(got.value);
      expected.file = row.file;  // each file lies in its own scratch folder
      CHECK(row == expected);
    }
  }
  SECTION("only the files") {
    SessionNc session;
    session.shown = {0};
    const auto& all = mov::test::ncgen::optional_session_variables();
    session.without = {all.begin(), all.end()};
    const auto got = round_trip(session);
    CHECK(got.warnings.empty());
    CHECK(got.value.dates == std::nullopt);
    CHECK(got.value.not_imported == LegacyNotImported{});
    const LegacyRow row = row_of(got.value);
    CHECK(row.shown);
    CHECK(not row.crs.has_value());
    CHECK(not row.calibration.has_value());
    CHECK(not row.time_shift.has_value());
    CHECK(not row.kind.has_value());
    CHECK(not row.line_style.has_value());
    CHECK(row.unusable.empty());
  }
}

TEST_CASE("legacy session: half a calibration", "[io][legacy_session]") {
  SessionNc session;
  session.multipliers = {3.28084};
  session.y_shifts = {2};
  SECTION("a half the version did not know is v4's default") {
    session.without = {"yshift"};
    CHECK(only_row(session).calibration == calibration(3.28084, 0));
    session.without = {"units"};
    CHECK(only_row(session).calibration == calibration(1, 2));
  }
  SECTION("a half that was never written leaves none") {
    session.y_shifts = {};
    const LegacyRow row = only_row(session);
    CHECK(not row.calibration.has_value());
    CHECK(row.unusable == std::vector{UnusableSetting{
                              .setting = LegacySetting::y_shift, .found = ""}});
  }
}

TEST_CASE("legacy session: the kinds of every version",
          "[io][legacy_session][regression][B22]") {
  using enum LegacyFileKind;
  const auto number = [](double kind) {
    SessionNc session;
    session.kinds = {kind};
    return only_row(session);
  };
  const auto word = [](std::string kind) {
    SessionNc session;
    session.kind_words = {std::move(kind)};
    return only_row(session);
  };
  SECTION("numbers") {
    using Case = std::pair<double, LegacyKindHint>;
    for (const auto& [n, kind] :
         std::array{Case{0, LegacyKindHint{adcirc_netcdf}},
                    Case{1, LegacyKindHint{dflow_netcdf}},
                    // 3.0.2 numbered these two in another way, and a later
                    // version that saves its session again keeps the number.
                    Case{2, LegacyKindHint{station_netcdf, adcirc_ascii}},
                    Case{3, LegacyKindHint{adcirc_ascii, imeds}},
                    Case{4, LegacyKindHint{imeds}},
                    Case{-99990, LegacyKindHint{adcirc_netcdf}},
                    Case{-99991, LegacyKindHint{dflow_netcdf}},
                    Case{-99992, LegacyKindHint{adcirc_ascii}},
                    Case{-99993, LegacyKindHint{imeds}}}) {
      INFO(n);
      CHECK(number(n).kind == kind);
    }
  }
  SECTION("a hint of two kinds") {
    const LegacyKindHint two{imeds, adcirc_ascii};
    CHECK(two == LegacyKindHint{adcirc_ascii, imeds});
    CHECK(
        std::ranges::equal(two.candidates(), std::array{adcirc_ascii, imeds}));
    CHECK(two.allows(io::FileType::imeds));
    CHECK(two.allows(io::FileType::adcirc_ascii));
    CHECK(not two.allows(io::FileType::adcirc_netcdf));
    const LegacyKindHint one{station_netcdf};
    CHECK(one != two);
    CHECK(std::ranges::equal(one.candidates(), std::array{station_netcdf}));
    CHECK(one.allows(io::FileType::legacy_station_netcdf));
    CHECK(not one.allows(io::FileType::hwm_csv));
  }
  SECTION("words") {
    using Case = std::pair<std::string, LegacyFileKind>;
    for (const auto& [text, kind] : std::array{
             Case{"IMEDS", imeds}, Case{"NETCDF", adcirc_netcdf},
             Case{"ADCIRC", adcirc_ascii}, Case{"NETCDF-ADCIRC", adcirc_netcdf},
             Case{"NETCDf-DFLOW", dflow_netcdf},
             Case{"NETCDF-DFLOW", dflow_netcdf},
             Case{"ASCII-ADCIRC", adcirc_ascii}, Case{"ASCII-IMEDS", imeds},
             Case{"-99993", imeds}}) {
      INFO(text);
      CHECK(word(text).kind == LegacyKindHint{kind});
    }
  }
  SECTION("what was no kind") {
    for (const double n : {5.0, -88888.0, 99.0}) {
      const LegacyRow row = number(n);
      CHECK(not row.kind.has_value());
      CHECK(row.unusable == std::vector{UnusableSetting{
                                .setting = LegacySetting::kind,
                                .found = std::to_string(static_cast<int>(n))}});
    }
    const LegacyRow row = word("ERROR");
    CHECK(not row.kind.has_value());
    CHECK(row.unusable ==
          std::vector{UnusableSetting{.setting = LegacySetting::kind,
                                      .found = "ERROR"}});
  }
  SECTION("as detect_file names them") {
    CHECK(io::file_type_of(adcirc_netcdf) == io::FileType::adcirc_netcdf);
    CHECK(io::file_type_of(dflow_netcdf) == io::FileType::dflow_netcdf);
    CHECK(io::file_type_of(station_netcdf) ==
          io::FileType::legacy_station_netcdf);
    CHECK(io::file_type_of(adcirc_ascii) == io::FileType::adcirc_ascii);
    CHECK(io::file_type_of(imeds) == io::FileType::imeds);
  }
}

TEST_CASE("legacy session: every factor of v4's unit menu, as v4 wrote it",
          "[io][legacy_session]") {
  // Six digits, QString::number's: what they read back as is what the
  // importer compares with.
  const std::vector<double> factors{
      3.28084, 0.3048,  39.3701,  12,      1609.34,     5280,     0.621371,
      1.60934, 2.23694, 0.44704,  1.46667, 1.94384,     0.514444, 0.592484,
      1.68781, 98.07,   0.010197, 9806.38, 0.000101974, 100,      0.01};
  SessionNc session;
  session.files.assign(factors.size(), "a.imeds");
  session.multipliers = factors;
  session.y_shifts.assign(factors.size(), 0);
  const LegacySession got = round_trip(session).value;
  REQUIRE(got.rows.size() == factors.size());
  for (std::size_t i = 0; i < factors.size(); ++i) {
    INFO(factors[i]);
    CHECK(row_of(got, i).calibration == calibration(factors[i], 0));
  }
}

TEST_CASE("legacy session: the time shift", "[io][legacy_session]") {
  const auto shift = [](double hours) {
    SessionNc session;
    session.x_shifts = {hours};
    return only_row(session);
  };
  CHECK(shift(-5).time_shift == -5h);
  CHECK(shift(0.1).time_shift == 6min);
  // v4 cut to whole milliseconds, which made 4.1 h one short.
  CHECK(shift(4.1).time_shift == 4h + 6min);
  CHECK(shift(0.333333).time_shift == 1'199'999ms);
  CHECK(shift(-0.333333).time_shift == -1'199'999ms);
  // More than any time a file can hold.
  const LegacyRow far = shift(1e300);
  CHECK(not far.time_shift.has_value());
  CHECK(far.unusable ==
        std::vector{UnusableSetting{.setting = LegacySetting::time_shift,
                                    .found = "1e+300"}});
  CHECK(shift(1.7e308).unusable.size() == 1);
}

TEST_CASE("legacy session: paths", "[io][legacy_session][regression][B20]") {
  const ScratchDir dir;
  SessionNc session;
  session.files = {"../data/a.imeds", "/data/b.imeds", R"(..\data\c.61)",
                   R"(\\host\share\d.imeds)", "data/"};
  session.names = {"A", "B", "C", "D", "E"};
  session.station_files = {".", "", "../stations.csv", "//host/share/s.csv",
                           ""};
  make_session_nc(dir / "s.mvs", session);
  const LegacySession got = read(dir / "s.mvs").value;
  REQUIRE(got.rows.size() == 5);
  const auto folder = dir.path().lexically_normal();
  CHECK(place(row_of(got, 0)) == folder.parent_path() / "data" / "a.imeds");
  CHECK(row_of(got, 0).file.stored == "../data/a.imeds");
  CHECK(place(row_of(got, 2)) == folder.parent_path() / "data" / "c.61");
  // "" and "." are v4's "no station file".
  CHECK(not row_of(got, 0).station_file.has_value());
  CHECK(not row_of(got, 1).station_file.has_value());
  CHECK(row_of(got, 0).unusable.empty());
  CHECK(must(row_of(got, 2).station_file).file_name == "stations.csv");
  // A server is never this session's own here.
  const auto* network =
      std::get_if<io::NetworkFile>(&got.rows.at(3)->file.location);
  REQUIRE(network != nullptr);
  CHECK(network->server == "host");
  CHECK(std::holds_alternative<io::NetworkFile>(
      must(row_of(got, 3).station_file).location));
  // The other rows stand though one names no file.
  REQUIRE(not got.rows.at(4).has_value());
  CHECK(got.rows.at(4).error() ==
        io::RowFault{.why = io::LegacyPathFault::no_file_name,
                     .found = "data/",
                     .name = "E"});
  if constexpr (io::native_path_style == io::PathStyle::posix) {
    CHECK(place(row_of(got, 1)) == "/data/b.imeds");
  }
}

TEST_CASE("legacy session: without a row", "[io][legacy_session]") {
  SessionNc session;
  session.files = {};
  session.names = session.colors = session.cold_starts = session.station_files =
      session.dflow_variables = {};
  session.kinds = session.x_shifts = session.y_shifts = session.multipliers =
      session.shown = session.epsg = session.layers = session.line_styles = {};
  const auto got = round_trip(session);
  CHECK(got.warnings.empty());
  CHECK(got.value.rows.empty());
  CHECK(got.value.not_imported.title);
}

TEST_CASE("legacy session: the dates v4 showed",
          "[io][legacy_session][regression]") {
  SessionNc session;
  session.auto_days = 0;
  const auto fault = [&] {
    const auto dates = round_trip(session).value.dates;
    return dates ? std::string{"none"} : dates.error().found;
  };
  SECTION("the end of the last day") {
    session.last_day = "2012-08-20 23:59:59";
    CHECK(round_trip(session).value.dates ==
          LegacyDateRange{.first = at("2012-08-20 00:00:00"),
                          .last = at("2012-08-20 23:59:59")});
  }
  SECTION("the first instant of the last day, as version 4 stored it") {
    session.last_day = "2012-08-20 00:00:00";
    CHECK(round_trip(session).value.dates ==
          LegacyDateRange{.first = at("2012-08-20 00:00:00"),
                          .last = at("2012-08-20 00:00:00")});
  }
  SECTION("backwards, no date, or none") {
    session.first_day = "2012-09-01 00:00:00";
    CHECK(fault() == "2012-09-01 00:00:00 to 2012-08-31 00:00:00");
    session.first_day = "soon";
    CHECK(fault() == "soon to 2012-08-31 00:00:00");
    session.first_day = "2012-08-20 00:00:00";
    session.without = {"enddate"};
    CHECK(fault() == "2012-08-20 00:00:00 to ");
  }
  SECTION("a switch that was never written") {
    session.auto_days = NC_FILL_INT;
    CHECK(fault().empty());
  }
  SECTION("all data, whatever the dates") {
    session.auto_days = 1;
    session.first_day = "soon";
    CHECK(round_trip(session).value.dates == std::nullopt);
  }
}

TEST_CASE("legacy session: what v5 does not import, one by one",
          "[io][legacy_session]") {
  SessionNc session;
  session.title = session.x_label = session.y_label = "";
  const auto left = [&] { return round_trip(session).value.not_imported; };
  CHECK(left() == LegacyNotImported{});
  SECTION("the title") {
    session.title = "T";
    CHECK(left() == LegacyNotImported{
                        .title = true, .axis_labels = false, .y_range = false});
  }
  SECTION("either label") {
    session.y_label = "Y";
    CHECK(left().axis_labels);
    session.y_label = "";
    session.x_label = "X";
    CHECK(left().axis_labels);
  }
  SECTION("the y range") {
    session.auto_y = 0;
    CHECK(left().y_range);
    session.auto_y = NC_FILL_INT;
    CHECK(not left().y_range);
  }
}

TEST_CASE("legacy session: v4's line styles are the nearest of ours",
          "[io][legacy_session]") {
  using enum io::LineStyle;
  SessionNc session;
  const auto read_as = [&session](double style) {
    session.line_styles = {style};
    const LegacyRow row = only_row(session);
    CHECK(row.unusable.empty());
    return row.line_style;
  };
  SECTION("solid") { CHECK(read_as(1) == solid); }
  SECTION("dashes") { CHECK(read_as(2) == long_dashes); }
  SECTION("dashes and dots") { CHECK(read_as(3) == dotted); }
  SECTION("dashes and two dots") { CHECK(read_as(4) == dotted); }
  SECTION("no line") { CHECK(read_as(0) == solid); }
  SECTION("a number that v4 did not know, which it drew solid") {
    CHECK(read_as(5) == solid);
    CHECK(read_as(-1) == solid);
  }
  SECTION("one that was never written") {
    session.line_styles = {NC_FILL_INT};
    const LegacyRow row = only_row(session);
    CHECK(not row.line_style.has_value());
    CHECK(row.unusable ==
          std::vector{UnusableSetting{.setting = LegacySetting::line_style,
                                      .found = ""}});
  }
}

TEST_CASE("legacy session: what a failed save left (B19)",
          "[io][legacy_session][regression][B19]") {
  // v4 wrote row by row over the old file: its last rows are unwritten.
  SessionNc session;
  session.files = {"a.61.nc", "b.61.nc", "c.61.nc"};
  session.names = {"A", "B"};
  session.kinds = session.epsg = session.shown = session.layers =
      session.line_styles = {};
  session.multipliers = {1};
  session.x_shifts = session.y_shifts = {0};
  const auto got = round_trip(session);
  CHECK(got.warnings.empty());
  const LegacyRow row = row_of(got.value, 1);
  CHECK(row.name == "B");
  CHECK(row.shown);
  CHECK(not row.calibration.has_value());
  std::vector<LegacySetting> lost;
  for (const UnusableSetting& u : row.unusable) {
    CHECK(u.found.empty());
    lost.push_back(u.setting);
  }
  // In the order of the row; its texts are empty, which says nothing.
  CHECK(lost == std::vector{LegacySetting::kind, LegacySetting::crs,
                            LegacySetting::multiplier, LegacySetting::y_shift,
                            LegacySetting::time_shift, LegacySetting::shown,
                            LegacySetting::line_style});
  SECTION("a row whose file was not written") {
    session.files = {"a.61.nc", ""};
    session.names = {"A", "B"};
    const auto rows = round_trip(session).value.rows;
    CHECK(rows.at(0).has_value());
    REQUIRE(not rows.at(1).has_value());
    CHECK(rows.at(1).error() == io::RowFault{.why = io::LegacyPathFault::empty,
                                             .found = "",
                                             .name = "B"});
  }
}
