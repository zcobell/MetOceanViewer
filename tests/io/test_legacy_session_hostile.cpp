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
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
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
using mov::test::ncgen::make_chunked_session_nc;
using mov::test::ncgen::make_damaged_session_nc;
using mov::test::ncgen::SessionChunks;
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

// The most memory this process has held since the last reset, by Linux's own
// count (0 elsewhere).
void reset_peak_memory() { std::ofstream{"/proc/self/clear_refs"} << "5"; }
long peak_memory_kb() {
  std::ifstream status{"/proc/self/status"};
  for (std::string line; std::getline(status, line);) {
    if (line.starts_with("VmHWM:")) {
      return std::stol(line.substr(6));
    }
  }
  return 0;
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
    CHECK(rows[0].error() ==
          io::RowFault{
              .why = io::LegacyPathFault::too_long,
              .found = std::string(io::ParseError::max_context_bytes, 'x'),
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
  SECTION("more than 16 MiB in one variable, each short enough") {
    const ScratchDir dir;
    SessionNc session;
    session.files.assign(257, longest);
    make_session_nc(dir / "s.mvs", session);
    const auto error = refusal(dir / "s.mvs");
    CHECK(status_of(error) == too_large);
    CHECK(std::get<io::NcError>(error).object == "timeseries_filename");
  }
  SECTION("the same in a variable a session can lack") {
    const ScratchDir dir;
    SessionNc session;
    session.files.assign(257, "a.imeds");
    session.names.assign(257, longest);
    make_session_nc(dir / "s.mvs", session);
    const auto error = refusal(dir / "s.mvs");
    CHECK(status_of(error) == too_large);
    CHECK(std::get<io::NcError>(error).object == "timeseries_names");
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
    // In the warnings once, and in the row by the setting it takes away.
    using Case = std::tuple<const char*, nc_type, LegacySetting>;
    for (const auto& [name, type, setting] : std::array{
             Case{"timeseries_names", NC_INT, LegacySetting::name},
             Case{"timeseries_colors", NC_CHAR, LegacySetting::color},
             Case{"timeseries_filetype", NC_INT64, LegacySetting::kind},
             Case{"timeseries_epsg", NC_STRING, LegacySetting::crs},
             Case{"timeseries_xshift", NC_CHAR, LegacySetting::time_shift},
             Case{"timeseries_units", NC_UINT, LegacySetting::multiplier},
             Case{"timeseries_checkState", NC_UBYTE, LegacySetting::shown},
             Case{"timeseries_linestyle", NC_STRING, LegacySetting::line_style},
             Case{"timeseries_dflowvar", NC_INT,
                  LegacySetting::dflow_variable}}) {
      INFO(name);
      const auto got = with_variables(
          [&](Cdf& nc, int rows, int /*one*/) { nc.var(name, type, {rows}); });
      CHECK(got.warnings == skipped(name));
      const auto row = value_of(got.value.rows.at(0));
      CHECK(row.shown);
      CHECK(row.unusable ==
            std::vector{UnusableSetting{.setting = setting, .found = ""}});
    }
  }
  SECTION("one half of the calibration") {
    const auto row = value_of(
        with_variables([](Cdf& nc, int rows, int /*one*/) {
          nc.put1(nc.var("timeseries_yshift", NC_DOUBLE, {rows}), {0}, 2);
          nc.var("timeseries_units", NC_STRING, {rows});
        }).value.rows.at(0));
    CHECK(not row.calibration.has_value());
  }
  SECTION("the switch of the dates") {
    const auto got = with_variables([](Cdf& nc, int /*rows*/, int one) {
      nc.var("timeseries_autodate", NC_STRING, {one});
    });
    CHECK(got.warnings == skipped("timeseries_autodate"));
    CHECK(got.value.dates == std::unexpected{io::DateRangeFault{.found = ""}});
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
            nc.chunked("timeseries_autoy", NC_INT,
                       {nc.dim("huge", std::size_t{1} << 40U)}, {1});
          }).warnings == skipped("timeseries_autoy"));
    // v4 itself read the first element of whatever was there.
    CHECK(with_variables([](Cdf& nc, int /*rows*/, int /*one*/) {
            nc.put_strings(nc.var("timeseries_plottitle", NC_STRING),
                           {"Scalar"});
          }).value.not_imported.title);
  }
  SECTION("numbers of another type that say the same") {
    const auto row = value_of(
        with_variables([](Cdf& nc, int rows, int /*one*/) {
          nc.put1(nc.var("timeseries_epsg", NC_DOUBLE, {rows}), {0}, 26915);
          nc.put1(nc.var("timeseries_yshift", NC_SHORT, {rows}), {0}, 2);
        }).value.rows.at(0));
    CHECK(row.crs == value_of(mov::core::Epsg::make(26915)));
    CHECK(mov::test::must(row.calibration).offset() == 2);
  }
}

TEST_CASE("legacy session: a variable that cannot be read costs only itself",
          "[io][legacy_session][regression]") {
  const ScratchDir dir;
  const auto check_only_the_shift_is_lost = [&] {
    const auto got = value_of(io::read_legacy_session(dir / "s.mvs", {}));
    CHECK(got.warnings ==
          std::vector{Warning{.code = WarningCode::skipped_variable,
                              .subject = "timeseries_xshift"}});
    const auto row = value_of(got.value.rows.at(0));
    CHECK(row.name == "A");
    CHECK(row.unusable ==
          std::vector{UnusableSetting{.setting = LegacySetting::time_shift,
                                      .found = ""}});
  };
  SECTION("damage on the disk") {
    make_damaged_session_nc(dir / "s.mvs");
    check_only_the_shift_is_lost();
  }
  SECTION("an attribute its numbers cannot be read with") {
    {
      Cdf nc{dir / "s.mvs"};
      const int rows = nc.dim("ntimeseries", 1);
      nc.put_strings(nc.var("timeseries_filename", NC_STRING, {rows}),
                     {"a.imeds"});
      nc.put_strings(nc.var("timeseries_names", NC_STRING, {rows}), {"A"});
      nc.text(nc.var("timeseries_xshift", NC_DOUBLE, {rows}), "scale_factor",
              "two");
    }
    check_only_the_shift_is_lost();
  }
}

TEST_CASE("legacy session: chunks far beyond the rows",
          "[io][legacy_session][regression]") {
  const ScratchDir dir;
  constexpr std::size_t most = io::max_legacy_rows;
  // netCDF-C's own chunks of an unlimited dimension are longer than the rows.
  make_chunked_session_nc(dir / "s.mvs", 3, {.texts = most, .numbers = most});
  CHECK(
      value_of(io::read_legacy_session(dir / "s.mvs", {})).value.rows.size() ==
      3);
  const auto refused = [&](const SessionChunks& chunks) {
    make_chunked_session_nc(dir / "s.mvs", 3, chunks);
    const auto error = refusal(dir / "s.mvs");
    CHECK(status_of(error) == too_large);
    return std::get<io::NcError>(error).object;
  };
  CHECK(refused({.texts = most + 1, .numbers = 1}) == "timeseries_filename");
  CHECK(refused({.texts = 1, .numbers = most + 1}) == "timeseries_xshift");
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
  CHECK(not with(&SessionNc::shown, 2.0).shown);

  // No number at all: nothing of it to show.
  for (const double value : {std::numeric_limits<double>::infinity(),
                             std::numeric_limits<double>::quiet_NaN()}) {
    const auto row = with(&SessionNc::multipliers, value);
    CHECK(not row.calibration.has_value());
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
    CHECK(not row.crs.has_value());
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
  make_session_nc(dir / "s.mvs", session);
  const auto got = value_of(io::read_legacy_session(dir / "s.mvs", {}));
  CHECK(got.warnings ==
        std::vector{Warning{.code = WarningCode::invalid_utf8_replaced,
                            .subject = "timeseries_names",
                            .count = 2}});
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
                     .found = "c\xef\xbf\xbd.nc",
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

// Hidden: what a small file costs whose numbers are in a chunk of 128 MiB.
TEST_CASE("legacy session: time and memory of huge chunks",
          "[.][benchmark][linux]") {
  const ScratchDir dir;
  make_chunked_session_nc(dir / "s.mvs", 100,
                          {.texts = 512, .numbers = std::size_t{1} << 24U});
  WARN("a file of " << std::filesystem::file_size(dir / "s.mvs") << " bytes");
  reset_peak_memory();
  const auto start = std::chrono::steady_clock::now();
  const bool read = io::read_legacy_session(dir / "s.mvs", {}).has_value();
  const std::chrono::duration<double, std::milli> took =
      std::chrono::steady_clock::now() - start;
  WARN((read ? "read" : "refused") << " in " << took.count() << " ms, peak "
                                   << peak_memory_kb() / 1024 << " MiB");
  CHECK(took.count() > 0);
}
