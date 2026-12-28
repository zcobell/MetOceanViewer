// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// read_legacy_session on files v4 did not write: what is missing, of another
// type or shape, longer than a session can be, or not a session.

#include <netcdf.h>

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "legacy_session_fixtures.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/io/error.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/scratch_dir.hpp"
#include "nc_build.hpp"
#include "nc_test_helpers.hpp"

namespace {

namespace io = mov::io;
using io::FormatErrc;
using io::LegacySession;
using io::LegacySetting;
using io::UnusableSetting;
using io::Warning;
using io::WarningCode;
using io::WrapperFault;
using mov::test::ScratchDir;
using mov::test::nc::error_of;
using mov::test::nc::status_of;
using mov::test::nc::value_of;
using mov::test::ncgen::Cdf;
using mov::test::ncgen::SessionNc;

io::Error refusal(const std::filesystem::path& path,
                  const io::ReadContext& ctx = {}) {
  return error_of(io::read_legacy_session(path, ctx));
}

io::FormatError format_error(const io::Error& error) {
  return std::get<io::FormatError>(error);
}

const io::NcStatus too_large{WrapperFault::too_large};

// A session with one row whose optional variables `add` defines.
io::Read<LegacySession> with_variables(
    const std::function<void(Cdf&, int rows, int one)>& add) {
  const ScratchDir dir;
  {
    Cdf nc{dir / "s.mvs"};
    const int rows = nc.dim("ntimeseries", 1);
    const int one = nc.dim("one", 1);
    nc.put_strings(nc.var("timeseries_filename", NC_STRING, {rows}),
                   {"a.imeds"});
    add(nc, rows, one);
    nc.close();
  }
  return value_of(io::read_legacy_session(dir / "s.mvs", {}));
}

io::LegacyRow row_with(const SessionNc& session) {
  const ScratchDir dir;
  make_session_nc(dir / "s.mvs", session);
  auto read = value_of(io::read_legacy_session(dir / "s.mvs", {}));
  return value_of(read.value.rows.at(0));
}

}  // namespace

TEST_CASE("legacy session: files that are none", "[io][legacy_session]") {
  const ScratchDir dir;
  SECTION("a missing file") {
    CHECK(status_of(refusal(dir / "none.mvs")).has_value());
  }
  SECTION("no netCDF") {
    mov::test::write_bytes(dir / "s.mvs", "a session\n");
    CHECK(status_of(refusal(dir / "s.mvs")).has_value());
  }
  SECTION("a session cut short") {
    const auto bytes = mov::test::read_bytes(
        mov::test::fixture("io/session/legacy_new_format.mvs"));
    mov::test::write_bytes(dir / "s.mvs", bytes.substr(0, bytes.size() / 2));
    CHECK(status_of(refusal(dir / "s.mvs")).has_value());
  }
  SECTION("without the dimension") {
    {
      Cdf nc{dir / "s.mvs"};
      nc.var("timeseries_filename", NC_STRING, {nc.dim("n", 1)});
    }
    const auto error = format_error(refusal(dir / "s.mvs"));
    CHECK(error.code == FormatErrc::missing_dimension);
    CHECK(error.subject == "ntimeseries");
  }
  SECTION("without the files") {
    SessionNc session;
    session.without = {"filename"};
    make_session_nc(dir / "s.mvs", session);
    const auto error = format_error(refusal(dir / "s.mvs"));
    CHECK(error.code == FormatErrc::missing_variable);
    CHECK(error.subject == "timeseries_filename");
  }
  SECTION("files over another dimension, or two") {
    {
      Cdf nc{dir / "other.mvs"};
      nc.dim("ntimeseries", 2);
      nc.var("timeseries_filename", NC_STRING, {nc.dim("n", 2)});
    }
    {
      Cdf nc{dir / "two.mvs"};
      const int rows = nc.dim("ntimeseries", 2);
      nc.var("timeseries_filename", NC_STRING, {rows, rows});
    }
    {
      Cdf nc{dir / "scalar.mvs"};
      nc.dim("ntimeseries", 1);
      nc.var("timeseries_filename", NC_STRING);
    }
    for (const char* name : {"other.mvs", "two.mvs", "scalar.mvs"}) {
      INFO(name);
      CHECK(format_error(refusal(dir / name)).code ==
            FormatErrc::dimension_mismatch);
    }
  }
  SECTION("files that are no texts") {
    for (const nc_type type : {NC_INT, NC_CHAR, NC_DOUBLE}) {
      {
        Cdf nc{dir / "s.mvs"};
        nc.var("timeseries_filename", type, {nc.dim("ntimeseries", 1)});
      }
      INFO(type);
      CHECK(status_of(refusal(dir / "s.mvs")) ==
            io::NcStatus{WrapperFault::type_mismatch});
    }
  }
}

TEST_CASE("legacy session: a count that lies", "[io][legacy_session]") {
  const ScratchDir dir;
  SECTION("a dimension of 2^40 rows") {
    {
      Cdf nc{dir / "s.mvs"};
      nc.chunked("timeseries_filename", NC_STRING,
                 {nc.dim("ntimeseries", std::size_t{1} << 40U)}, {1});
    }
    const auto error = refusal(dir / "s.mvs");
    CHECK(status_of(error) == too_large);
    CHECK(std::get<io::NcError>(error).object == "ntimeseries");
  }
  SECTION("one row more than a session may have") {
    const auto rows = [&](std::size_t count) {
      Cdf nc{dir / "s.mvs"};
      nc.put_strings(nc.var("timeseries_filename", NC_STRING,
                            {nc.dim("ntimeseries", count)}),
                     std::vector<std::string>(count, "a.imeds"));
      nc.close();
      return io::read_legacy_session(dir / "s.mvs", {});
    };
    CHECK(value_of(rows(io::max_legacy_rows)).value.rows.size() ==
          io::max_legacy_rows);
    CHECK(status_of(error_of(rows(io::max_legacy_rows + 1))) == too_large);
  }
  SECTION("the caller's own, smaller limit") {
    SessionNc session;
    session.files = {"a", "b", "c"};
    make_session_nc(dir / "s.mvs", session);
    io::ReadContext ctx;
    ctx.limits.max_elements = 2;
    CHECK(status_of(refusal(dir / "s.mvs", ctx)) == too_large);
  }
}

TEST_CASE("legacy session: texts longer than a session has",
          "[io][legacy_session]") {
  const std::string longest(io::max_legacy_text_bytes, 'x');
  const std::string over = longest + "x";
  SECTION("a path") {
    const ScratchDir dir;
    SessionNc session;
    session.files = {over, longest, "a.imeds"};
    session.names = {"Too long", "Longest", "Short"};
    make_session_nc(dir / "s.mvs", session);
    const auto rows =
        value_of(io::read_legacy_session(dir / "s.mvs", {})).value.rows;
    REQUIRE(rows.size() == 3);
    REQUIRE(not rows[0].has_value());
    CHECK(rows[0].error() == io::RowFault{.why = io::LegacyPathFault::too_long,
                                          .name = "Too long"});
    CHECK(rows[1].has_value());
    CHECK(rows[2].has_value());
  }
  SECTION("any other text of a row") {
    SessionNc session;
    session.names = session.colors = session.cold_starts =
        session.station_files = session.dflow_variables = {over};
    const auto row = row_with(session);
    CHECK(row.name.empty());
    CHECK(not row.dflow.has_value());
    const std::string cut(io::ParseError::max_context_bytes, 'x');
    std::vector<UnusableSetting> expected;
    for (const auto setting :
         {LegacySetting::name, LegacySetting::color, LegacySetting::cold_start,
          LegacySetting::station_file, LegacySetting::dflow_variable}) {
      expected.push_back({.setting = setting, .found = cut});
    }
    CHECK(row.unusable == expected);
  }
  SECTION("a label") {
    const ScratchDir dir;
    SessionNc session;
    session.title = longest;
    session.x_label = over;
    make_session_nc(dir / "s.mvs", session);
    const auto got = value_of(io::read_legacy_session(dir / "s.mvs", {})).value;
    CHECK(got.title == longest);
    CHECK(got.x_label.empty());
    REQUIRE(got.unusable.size() == 1);
    CHECK(got.unusable.front().setting == LegacySetting::x_label);
  }
  SECTION("more than 16 MiB in one variable, each short enough") {
    const ScratchDir dir;
    SessionNc session;
    session.files.assign(257, longest);
    make_session_nc(dir / "s.mvs", session);
    const auto error = refusal(dir / "s.mvs");
    CHECK(status_of(error) == too_large);
    CHECK(std::get<io::NcError>(error).object == "timeseries_filename");
  }
}

TEST_CASE("legacy session: strings without an end", "[io][legacy_session]") {
  const ScratchDir dir;
  SessionNc session;
  session.files = {"abcdefgh", "short", "abcdefghi"};
  make_fixed_width_session_nc(dir / "s.mvs", session, 8);
  const auto rows =
      value_of(io::read_legacy_session(dir / "s.mvs", {})).value.rows;
  REQUIRE(rows.size() == 3);
  CHECK(value_of(rows[0]).file.stored == "abcdefgh");
  CHECK(value_of(rows[1]).file.stored == "short");
  CHECK(value_of(rows[2]).file.stored == "abcdefgh");
}

TEST_CASE("legacy session: variables of another type or shape are left out",
          "[io][legacy_session]") {
  const auto skipped = [](std::string name) {
    return std::vector{Warning{.code = WarningCode::skipped_variable,
                               .subject = std::move(name)}};
  };
  SECTION("types") {
    using Case = std::pair<const char*, nc_type>;
    for (const auto& [name, type] :
         std::array{Case{"timeseries_names", NC_INT},
                    Case{"timeseries_colors", NC_CHAR},
                    Case{"timeseries_filetype", NC_INT64},
                    Case{"timeseries_epsg", NC_STRING},
                    Case{"timeseries_xshift", NC_CHAR},
                    Case{"timeseries_units", NC_UINT},
                    Case{"timeseries_checkState", NC_UBYTE}}) {
      INFO(name);
      const auto got = with_variables(
          [&](Cdf& nc, int rows, int /*one*/) { nc.var(name, type, {rows}); });
      CHECK(got.warnings == skipped(name));
      const auto row = value_of(got.value.rows.at(0));
      CHECK(row.shown);
      CHECK(row.crs == mov::core::Epsg::wgs84());
      CHECK(row.unusable.empty());
    }
  }
  SECTION("shapes") {
    CHECK(with_variables([](Cdf& nc, int /*rows*/, int one) {
            // As long as the rows, and yet not over them.
            nc.var("timeseries_names", NC_STRING, {one});
          }).warnings == skipped("timeseries_names"));
    CHECK(with_variables([](Cdf& nc, int /*rows*/, int /*one*/) {
            nc.var("timeseries_yshift", NC_DOUBLE);
          }).warnings == skipped("timeseries_yshift"));
    CHECK(with_variables([](Cdf& nc, int rows, int one) {
            nc.var("timeseries_filetype", NC_STRING, {rows, one});
          }).warnings == skipped("timeseries_filetype"));
    CHECK(with_variables([](Cdf& nc, int /*rows*/, int /*one*/) {
            nc.var("timeseries_plottitle", NC_STRING, {nc.dim("two", 2)});
          }).warnings == skipped("timeseries_plottitle"));
    CHECK(with_variables([](Cdf& nc, int /*rows*/, int /*one*/) {
            nc.chunked("timeseries_ymin", NC_DOUBLE,
                       {nc.dim("huge", std::size_t{1} << 40U)}, {1});
          }).warnings == skipped("timeseries_ymin"));
    // v4 itself read the first element of whatever was there.
    CHECK(with_variables([](Cdf& nc, int /*rows*/, int /*one*/) {
            nc.put_strings(nc.var("timeseries_plottitle", NC_STRING),
                           {"Scalar"});
          }).value.title == "Scalar");
  }
  SECTION("numbers of another type that say the same") {
    const auto row = value_of(
        with_variables([](Cdf& nc, int rows, int /*one*/) {
          nc.put1(nc.var("timeseries_epsg", NC_DOUBLE, {rows}), {0}, 26915);
          nc.put1(nc.var("timeseries_yshift", NC_SHORT, {rows}), {0}, 2);
        }).value.rows.at(0));
    CHECK(row.crs == value_of(mov::core::Epsg::make(26915)));
    CHECK(row.calibration.offset() == 2);
  }
  SECTION("an attribute that makes the numbers unreadable") {
    const ScratchDir dir;
    {
      Cdf nc{dir / "s.mvs"};
      const int rows = nc.dim("ntimeseries", 1);
      nc.put_strings(nc.var("timeseries_filename", NC_STRING, {rows}), {"a"});
      nc.text(nc.var("timeseries_units", NC_DOUBLE, {rows}), "scale_factor",
              "two");
    }
    const auto error = refusal(dir / "s.mvs");
    CHECK(status_of(error).has_value());
    CHECK(std::get<io::NcError>(error).object.contains("scale_factor"));
  }
}

TEST_CASE("legacy session: values that say nothing usable",
          "[io][legacy_session]") {
  const auto unusable = [](LegacySetting setting, std::string found) {
    return std::vector{
        UnusableSetting{.setting = setting, .found = std::move(found)}};
  };
  const auto with = [](auto SessionNc::* member, auto value) {
    SessionNc session;
    session.dflow_variables = {"salinity"};
    (session.*member) = {std::move(value)};
    return row_with(session);
  };
  for (const char* color : {"red", "#12345", "#1234567", "#12345g", "#+10000",
                            "#-1-1-1", " #12345"}) {
    INFO(color);
    const auto row = with(&SessionNc::colors, std::string{color});
    CHECK(not row.color.has_value());
    CHECK(row.unusable == unusable(LegacySetting::color, color));
  }
  for (const char* start : {"yesterday", "2012-02-30 00:00:00",
                            "20/08/2012 00:00", "2012-08-20 00:00:00 "}) {
    INFO(start);
    CHECK(with(&SessionNc::cold_starts, std::string{start}).unusable ==
          unusable(LegacySetting::cold_start, start));
  }
  CHECK(with(&SessionNc::station_files, std::string{"data/"}).unusable ==
        unusable(LegacySetting::station_file, "data/"));
  for (const double code : {0.0, -1.0}) {
    INFO(code);
    CHECK(with(&SessionNc::epsg, code).unusable ==
          unusable(LegacySetting::crs, code == 0.0 ? "0" : "-1"));
  }
  CHECK(with(&SessionNc::layers, 0.0).unusable ==
        unusable(LegacySetting::dflow_layer, "0"));
  CHECK(mov::test::must(with(&SessionNc::layers, 0.0).dflow).layer == 1);
  for (const double style : {5.0, -1.0}) {
    INFO(style);
    const auto row = with(&SessionNc::line_styles, style);
    CHECK(row.line_style == io::LegacyLineStyle::solid);
    CHECK(row.unusable ==
          unusable(LegacySetting::line_style, style == 5.0 ? "5" : "-1"));
  }
  CHECK(not with(&SessionNc::shown, 2.0).shown);

  // No number at all: nothing of it to show.
  for (const double value : {std::numeric_limits<double>::infinity(),
                             std::numeric_limits<double>::quiet_NaN()}) {
    const auto row = with(&SessionNc::multipliers, value);
    CHECK(row.calibration == mov::core::Calibration{});
    CHECK(row.unusable == unusable(LegacySetting::multiplier, ""));
    CHECK(with(&SessionNc::x_shifts, value).unusable ==
          unusable(LegacySetting::time_shift, ""));
  }
  // A code that is no whole number, or none an int holds.
  for (const double value : {4326.5, 1e12}) {
    INFO(value);
    const auto got = with_variables([&](Cdf& nc, int rows, int /*one*/) {
      nc.put1(nc.var("timeseries_epsg", NC_DOUBLE, {rows}), {0}, value);
      nc.put1(nc.var("timeseries_filetype", NC_DOUBLE, {rows}), {0}, value);
    });
    const auto row = value_of(got.value.rows.at(0));
    CHECK(row.crs == mov::core::Epsg::wgs84());
    CHECK(not row.kind.has_value());
    CHECK(row.unusable.size() == 2);
  }
}

TEST_CASE("legacy session: bytes that are not UTF-8", "[io][legacy_session]") {
  const ScratchDir dir;
  SessionNc session;
  session.files = {"a.nc", "b.nc", "c\xff.nc"};
  session.names = {"A\xff", "B", "C\xff"};
  session.dflow_variables = {"u\xff", "", ""};
  session.colors = {"\xff", "", ""};
  session.title = "T\xff";
  make_session_nc(dir / "s.mvs", session);
  const auto got = value_of(io::read_legacy_session(dir / "s.mvs", {}));
  CHECK(got.warnings ==
        std::vector{Warning{.code = WarningCode::invalid_utf8_replaced,
                            .subject = "timeseries_names",
                            .count = 2},
                    Warning{.code = WarningCode::invalid_utf8_replaced,
                            .subject = "timeseries_plottitle"}});
  CHECK(got.value.title == "T\xef\xbf\xbd");
  const auto row = value_of(got.value.rows.at(0));
  CHECK(row.name == "A\xef\xbf\xbd");
  CHECK(row.unusable ==
        std::vector{UnusableSetting{.setting = LegacySetting::color,
                                    .found = "\xef\xbf\xbd"},
                    UnusableSetting{.setting = LegacySetting::dflow_variable,
                                    .found = "u\xef\xbf\xbd"}});
  REQUIRE(not got.value.rows.at(2).has_value());
  CHECK(got.value.rows.at(2).error() ==
        io::RowFault{.why = io::LegacyPathFault::invalid_utf8,
                     .name = "C\xef\xbf\xbd"});
}

TEST_CASE("legacy session: cancelled", "[io][legacy_session]") {
  const auto stopped =
      refusal(mov::test::fixture("io/session/legacy_new_format.mvs"),
              {.limits = {}, .stop = io::StopToken{[] { return true; }}});
  CHECK(std::holds_alternative<io::Cancelled>(stopped));
}

// Hidden: what the largest session costs.
TEST_CASE("legacy session: time of the largest", "[.][benchmark]") {
  const ScratchDir dir;
  SessionNc session;
  const std::size_t rows = io::max_legacy_rows;
  session.files.assign(rows, "../data/some/folder/run.61.nc");
  session.names.assign(rows, "Run");
  session.colors.assign(rows, "#00ff00");
  session.cold_starts.assign(rows, "2012-08-20 00:00:00");
  session.station_files.assign(rows, "");
  session.dflow_variables.assign(rows, "");
  session.kinds.assign(rows, 0);
  session.x_shifts = session.y_shifts = session.kinds;
  session.multipliers.assign(rows, 1);
  session.shown = session.epsg = session.layers = session.line_styles =
      session.multipliers;
  make_session_nc(dir / "s.mvs", session);
  const auto start = std::chrono::steady_clock::now();
  const auto got = value_of(io::read_legacy_session(dir / "s.mvs", {}));
  const std::chrono::duration<double, std::milli> took =
      std::chrono::steady_clock::now() - start;
  WARN("10,000 rows in " << took.count() << " ms");
  CHECK(got.value.rows.size() == rows);
}
