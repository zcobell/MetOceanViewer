// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The daily station netCDF file (docs/station-netcdf.md 16, decision 34):
// the statistic to cell-method mapping, what the writer writes (raw
// netCDF-C) and refuses, the round trip through read_daily_station_netcdf,
// and the reader's refusals.

#include <netcdf.h>

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "foreign_fixtures.hpp"
#include "legacy_fixtures.hpp"
#include "mov/core/daily_series.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/scratch_dir.hpp"
#include "nc_edit.hpp"
#include "nc_header_dump.hpp"
#include "station_nc_support.hpp"

namespace {

using namespace mov::test::snc;  // NOLINT(google-build-using-namespace)
namespace core = mov::core;
namespace io = mov::io;
namespace station_nc = mov::test::station_nc;
using core::Quantity;
using core::usgs::StatisticId;
using io::FormatErrc;
using io::StationNcLayout;
using io::WarningCode;
using mov::test::ScratchDir;
using std::chrono::local_days;

constexpr double fill = NC_FILL_DOUBLE;
constexpr std::int64_t ms_per_day = 86'400'000;
/// The last day whose 00:00 the format holds: (2^53 - 1) / 86,400,000.
constexpr std::int64_t max_day = core::max_abs_time_ms / ms_per_day;

StatisticId statistic(std::string_view code) {
  const auto s = StatisticId::make(code);
  REQUIRE(s.has_value());
  return s.value_or(StatisticId::instantaneous());
}

local_days day(std::int64_t n) {
  // (days' rep may be 32 bits: the library's cast narrows)
  return local_days{std::chrono::duration_cast<std::chrono::days>(
      std::chrono::duration<std::int64_t, std::chrono::days::period>{n})};
}

core::SeriesMeta discharge() {
  return meta(Quantity::discharge, "Discharge", "m3 s-1");
}

/// A station's daily values on days `days` (numbers since 1970-01-01).
io::DailyAtStation daily(std::string id, const std::vector<std::int64_t>& days,
                         std::vector<core::Sample> samples,
                         core::SeriesMeta m = discharge(),
                         StatisticId stat = StatisticId::mean(),
                         std::optional<std::string> sublocation = {}) {
  std::vector<local_days> axis;
  axis.reserve(days.size());
  for (const std::int64_t n : days) {
    axis.push_back(day(n));
  }
  auto series = core::DailySeries::make(std::move(m), std::move(axis),
                                        std::move(samples), stat);
  REQUIRE(series.has_value());
  std::optional<core::usgs::Sublocation> sub;
  if (sublocation) {
    auto made = core::usgs::Sublocation::make(*sublocation);
    REQUIRE(made.has_value());
    sub = *std::move(made);
  }
  return {.station = station(std::move(id), "A site", 38.9, -77.1,
                             core::DataSource::usgs),
          .data = *std::move(series),
          .sublocation = std::move(sub)};
}

using Dailies = std::vector<io::DailyAtStation>;

std::expected<io::FileWritten, io::Error> write_daily(
    const std::filesystem::path& path, const Dailies& stations,
    const io::StationNcWriteOptions& options = {}) {
  return io::write_station_netcdf(path, stations, options,
                                  station_nc::canonical_now());
}

void must_write_daily(const std::filesystem::path& path,
                      const Dailies& stations) {
  const auto written = write_daily(path, stations);
  INFO((written ? std::string{} : mov::test::what(written.error())));
  REQUIRE(written.has_value());
  CHECK(written->warnings.empty());
}

std::expected<io::Read<io::DailyStationFile>, io::Error> read_daily(
    const std::filesystem::path& path, const io::ReadContext& ctx = {},
    const io::StationNcReadOptions& options = {}) {
  return io::read_daily_station_netcdf(path, io::AllStations{}, ctx, options);
}

io::Read<io::DailyStationFile> must_read_daily(
    std::expected<io::Read<io::DailyStationFile>, io::Error> result) {
  INFO((result ? std::string{} : mov::test::what(result.error())));
  REQUIRE(result.has_value());
  return *std::move(result);
}

/// write, then read: what came back.
io::Read<io::DailyStationFile> round_trip(const ScratchDir& dir,
                                          const Dailies& stations) {
  const auto path = dir / "daily.nc";
  must_write_daily(path, stations);
  return must_read_daily(read_daily(path));
}

io::FormatError write_error(const ScratchDir& dir, const Dailies& stations) {
  const auto path = dir / "refused.nc";
  const auto written = write_daily(path, stations);
  CHECK(not std::filesystem::exists(path));
  const auto validated = io::validate_station_netcdf(stations, {});
  const io::FormatError e = format_error_of(written);
  CHECK(format_error_of(validated) == e);
  return e;
}

io::FormatError daily_read_error(const std::filesystem::path& path) {
  const auto e = format_error_of(read_daily(path));
  return e;
}

/// The day numbers of a file's 00:00 times, as ms.
std::vector<double> day_ms(std::initializer_list<std::int64_t> days) {
  std::vector<double> out;
  for (const std::int64_t n : days) {
    out.push_back(static_cast<double>(n * ms_per_day));
  }
  return out;
}

}  // namespace

// ---- the statistic mapping (N5)
// ----------------------------------------------------------------

TEST_CASE("daily_cell_method names a CF method for exactly seven codes",
          "[io][station_nc][daily]") {
  using io::CellMethod;
  STATIC_REQUIRE(io::daily_cell_method(StatisticId::maximum()) ==
                 CellMethod::maximum);
  STATIC_REQUIRE(io::daily_cell_method(StatisticId::minimum()) ==
                 CellMethod::minimum);
  STATIC_REQUIRE(io::daily_cell_method(StatisticId::mean()) ==
                 CellMethod::mean);
  STATIC_REQUIRE(io::daily_cell_method(StatisticId::sum()) == CellMethod::sum);
  STATIC_REQUIRE(io::daily_cell_method(StatisticId::mode()) ==
                 CellMethod::mode);
  STATIC_REQUIRE(io::daily_cell_method(StatisticId::median()) ==
                 CellMethod::median);
  STATIC_REQUIRE(io::daily_cell_method(StatisticId::standard_deviation()) ==
                 CellMethod::standard_deviation);
  STATIC_REQUIRE(not io::daily_cell_method(StatisticId::instantaneous()));
  // The names are CF Appendix E's, and none is `point`.
  STATIC_REQUIRE(io::to_string(CellMethod::maximum) == "maximum");
  STATIC_REQUIRE(io::to_string(CellMethod::minimum) == "minimum");
  STATIC_REQUIRE(io::to_string(CellMethod::mean) == "mean");
  STATIC_REQUIRE(io::to_string(CellMethod::sum) == "sum");
  STATIC_REQUIRE(io::to_string(CellMethod::mode) == "mode");
  STATIC_REQUIRE(io::to_string(CellMethod::median) == "median");
  STATIC_REQUIRE(io::to_string(CellMethod::standard_deviation) ==
                 "standard_deviation");
  // AM, variance (unit squared), equivalent mean, skewness, tidal extremes, a
  // percentile, an N-day mean, the value at a time of day: no method, never
  // `point`.
  for (const std::string_view code :
       {"00004", "00005", "00010", "00012", "00013", "00021", "00024", "01250",
        "02007", "03030", "30800", "99999", "00000"}) {
    CAPTURE(code);
    CHECK(not io::daily_cell_method(statistic(code)));
  }
  // Total: every 5-digit code maps to a CF method or to nothing, and only
  // the seven to a method; none to `point`.
  std::size_t mapped = 0;
  for (int n = 0; n < 100000; ++n) {
    const auto method =
        io::daily_cell_method(statistic(std::format("{:05}", n)));
    if (method) {
      CHECK(io::to_string(*method) != "point");
      CHECK(not io::to_string(*method).empty());
      ++mapped;
    }
  }
  CHECK(mapped == 7);
}

TEST_CASE("on_unit_scale: a sum and a standard deviation convert by scale",
          "[io][station_nc][daily]") {
  using io::CellMethod;
  STATIC_REQUIRE(io::on_unit_scale(CellMethod::mean));
  STATIC_REQUIRE(io::on_unit_scale(CellMethod::maximum));
  STATIC_REQUIRE(io::on_unit_scale(CellMethod::minimum));
  STATIC_REQUIRE(io::on_unit_scale(CellMethod::mode));
  STATIC_REQUIRE(io::on_unit_scale(CellMethod::median));
  STATIC_REQUIRE(not io::on_unit_scale(CellMethod::sum));
  STATIC_REQUIRE(not io::on_unit_scale(CellMethod::standard_deviation));
}

// ---- what the writer writes
// --------------------------------------------------------------------

TEST_CASE("a daily file: time_basis, bounds and cell_methods (orthogonal)",
          "[io][station_nc][daily][write]") {
  const ScratchDir dir;
  const auto path = dir / "o.nc";
  must_write_daily(
      path, {daily("USGS-1", {19723, 19724, 19725}, {v(1), v(2), missing}),
             daily("USGS-2", {19723, 19724, 19725}, {v(3), v(4), v(5)})});
  const Inspect f{path};
  CHECK(f.text("", "metoceanviewer_format_version") == "1.1");
  CHECK(f.dim("time") == 3);
  CHECK(f.dim("nv") == 2);
  CHECK(not f.has_var("sublocation"));
  CHECK(not f.has_dim("sublocation_len"));
  CHECK(f.text("time", "units") == "milliseconds since 1970-01-01 00:00:00");
  CHECK(f.text("time", "bounds") == "time_bnds");
  CHECK(f.text("time", "time_basis") == "local_calendar_day");
  CHECK(f.text("time", "comment").has_value());
  CHECK(f.doubles("time") == day_ms({19723, 19724, 19725}));
  CHECK(f.dims_of("time_bnds") == std::vector<std::string>{"time", "nv"});
  CHECK(not f.att("time_bnds", "_FillValue"));
  CHECK(not f.chunks("time_bnds"));
  CHECK(f.doubles("time_bnds") ==
        day_ms({19723, 19724, 19724, 19725, 19725, 19726}));
  CHECK(f.text("discharge", "cell_methods") == "time: mean");
  CHECK(f.text("discharge", "usgs_statistic_id") == "00003");
  CHECK(f.text("discharge", "coordinates") ==
        "time lat lon station_id station_name");
  CHECK(f.doubles("discharge") == std::vector<double>{1, 2, fill, 3, 4, 5});
  CHECK(f.rows("station_provider") == std::vector<std::string>{"usgs", "usgs"});
}

TEST_CASE("a daily file: incomplete bounds padded with fill, sublocations",
          "[io][station_nc][daily][write]") {
  const ScratchDir dir;
  const auto path = dir / "i.nc";
  must_write_daily(path, {daily("USGS-1", {0, 1, 5}, {v(1), dry, v(2)},
                                discharge(), StatisticId::maximum()),
                          daily("USGS-2", {-3}, {v(4)}, discharge(),
                                StatisticId::maximum(), "Tailwater")});
  const Inspect f{path};
  CHECK(f.dim("obs") == 3);
  CHECK(f.dims_of("time_bnds") ==
        std::vector<std::string>{"station", "obs", "nv"});
  CHECK(f.att("time_bnds", "_FillValue") ==
        std::pair{NC_DOUBLE, std::size_t{1}});
  CHECK(f.chunks("time_bnds") == std::vector<std::size_t>{2, 3, 2});
  CHECK(f.deflate("time_bnds") == std::vector<int>{1, 1, 2});
  CHECK(f.doubles("time_bnds") ==
        std::vector<double>{0, 1.0 * ms_per_day, 1.0 * ms_per_day,
                            2.0 * ms_per_day, 5.0 * ms_per_day,
                            6.0 * ms_per_day, -3.0 * ms_per_day,
                            -2.0 * ms_per_day, fill, fill, fill, fill});
  CHECK(f.text("discharge", "cell_methods") == "time: maximum");
  CHECK(f.text("discharge", "usgs_statistic_id") == "00001");
  CHECK(f.text("discharge", "coordinates") ==
        "time lat lon station_id station_name sublocation");
  CHECK(f.dims_of("sublocation") ==
        std::vector<std::string>{"station", "sublocation_len"});
  CHECK(f.dim("sublocation_len") == 9);
  CHECK(f.rows("sublocation") ==
        std::vector<std::string>{std::string(9, '\0'), "Tailwater"});
  CHECK(f.text("sublocation", "_Encoding") == "utf-8");
  CHECK(f.bytes("discharge_status") ==
        std::vector<signed char>{1, 0, 1, 1, -128, -128});
}

TEST_CASE("a daily standard deviation of a temperature is a difference",
          "[io][station_nc][daily][write]") {
  const ScratchDir dir;
  const auto c = station_nc::daily_spread();
  const auto path = station_nc::write(c, dir.path());
  const Inspect f{path};
  CHECK(f.text("water_temperature", "units_metadata") ==
        "temperature: difference");
  CHECK(f.text("water_temperature", "cell_methods") ==
        "time: standard_deviation");
  CHECK(f.text("water_temperature", "usgs_statistic_id") == "00009");
  // The mean of a temperature stays on the scale.
  const auto mean_path = dir / "mean.nc";
  must_write_daily(mean_path,
                   {daily("USGS-1", {0}, {v(10)},
                          meta(Quantity::water_temperature, "t", "degC"))});
  CHECK(Inspect{mean_path}.text("water_temperature", "units_metadata") ==
        "temperature: on_scale");
}

TEST_CASE("the statistic decides units_metadata, also of a generic quantity",
          "[io][station_nc][daily][write]") {
  const ScratchDir dir;
  const auto probe = meta(generic("probe_temperature"), "probe", "degF");
  const auto spread = dir / "generic_spread.nc";
  must_write_daily(spread, {daily("USGS-1", {0}, {v(1)}, probe,
                                  StatisticId::standard_deviation())});
  CHECK(Inspect{spread}.text("probe_temperature", "units_metadata") ==
        "temperature: difference");
  const auto mean = dir / "generic_mean.nc";
  must_write_daily(mean, {daily("USGS-1", {0}, {v(50)}, probe)});
  CHECK(Inspect{mean}.text("probe_temperature", "units_metadata") ==
        "temperature: unknown");
  // No temperature, no units_metadata, whatever the statistic.
  const auto flow = dir / "flow.nc";
  must_write_daily(flow, {daily("USGS-1", {0}, {v(1)}, discharge(),
                                StatisticId::standard_deviation())});
  CHECK(not Inspect{flow}.text("discharge", "units_metadata"));
}

TEST_CASE("daily values convert to the canonical unit; a sum by scale only",
          "[io][station_nc][daily][write]") {
  const ScratchDir dir;
  const auto cfs = meta(Quantity::discharge, "Discharge", "ft3 s-1");
  const auto path = dir / "sum.nc";
  const auto written = write_daily(
      path,
      {daily("USGS-1", {0, 1}, {v(100), v(200)}, cfs, statistic("00006"))});
  REQUIRE(written.has_value());
  CHECK(written->warnings ==
        std::vector<io::Warning>{
            {.code = WarningCode::unit_converted, .subject = "discharge"}});
  CHECK(Inspect{path}.doubles("discharge") ==
        std::vector<double>{100 * 0.028316846592, 200 * 0.028316846592});
  CHECK(Inspect{path}.text("discharge", "cell_methods") == "time: sum");
}

// ---- what the writer refuses
// -------------------------------------------------------------------

TEST_CASE("the daily writer's refusals, in order",
          "[io][station_nc][daily][write][errors]") {
  const ScratchDir dir;
  SECTION("no element") {
    const io::FormatError e = write_error(dir, {});
    CHECK(e.code == FormatErrc::empty_collection);
  }
  SECTION("elements that differ from the first") {
    using Case = std::pair<io::DailyAtStation, std::string_view>;
    const std::array<Case, 5> cases{{
        {daily("B", {0}, {v(1)}, meta(Quantity::water_level, "Discharge", "m")),
         "quantity"},
        {daily("B", {0}, {v(1)}, meta(Quantity::discharge, "Flow", "m3 s-1")),
         "label"},
        {daily("B", {0}, {v(1)},
               meta(Quantity::discharge, "Discharge", "ft3 s-1")),
         "unit"},
        {daily("B", {0}, {v(1)},
               meta(generic("usgs_00065"), "Discharge", "m3 s-1",
                    core::VerticalDatum::navd88)),
         "quantity"},
        {daily("B", {0}, {v(1)}, discharge(), StatisticId::minimum()),
         "statistic"},
    }};
    for (const auto& [other, subject] : cases) {
      CAPTURE(subject);
      const io::FormatError e = write_error(
          dir, {daily("A", {0}, {v(1)}), daily("C", {0}, {v(2)}), other});
      CHECK(e.code == FormatErrc::inconsistent_metadata);
      CHECK(e.subject == subject);
      CHECK(e.station == std::size_t{2});
    }
  }
  SECTION("a datum that differs") {
    const auto level = [](std::optional<core::VerticalDatum> datum) {
      return meta(Quantity::water_level, "Gage height", "m", datum);
    };
    const io::FormatError e = write_error(
        dir, {daily("A", {0}, {v(1)}, level(core::VerticalDatum::stnd)),
              daily("B", {0}, {v(1)}, level(std::nullopt))});
    CHECK(e.code == FormatErrc::inconsistent_metadata);
    CHECK(e.subject == "datum");
    CHECK(e.station == std::size_t{1});
  }
  SECTION("a statistic without a CF method") {
    for (const std::string_view code : {"00011", "00010", "01250", "30800"}) {
      CAPTURE(code);
      const io::FormatError e = write_error(
          dir, {daily("A", {0}, {v(1)}, discharge(), statistic(code))});
      CHECK(e.code == FormatErrc::unsupported_statistic);
      CHECK(e.subject == code);
    }
  }
  SECTION("a repeated station") {
    const io::FormatError e =
        write_error(dir, {daily("A", {0}, {v(1)}), daily("B", {0}, {v(1)}),
                          daily("A", {1}, {v(1)})});
    CHECK(e.code == FormatErrc::duplicate_station_id);
    CHECK(e.subject == "A");
    CHECK(e.station == std::size_t{2});
  }
  SECTION("a day beyond the format's time range") {
    const io::FormatError e = write_error(
        dir,
        {daily("A", {0}, {v(1)}),
         daily("B", {-max_day, max_day, max_day + 1}, {v(1), v(2), v(3)})});
    CHECK(e.code == FormatErrc::time_out_of_range);
    CHECK(e.subject == "B");
    CHECK(e.station == std::size_t{1});
    CHECK(e.index == std::size_t{2});
    const io::FormatError before =
        write_error(dir, {daily("A", {-max_day - 1}, {v(1)})});
    CHECK(before.code == FormatErrc::time_out_of_range);
    CHECK(before.index == std::size_t{0});
  }
  SECTION("a generic token that names a variable of the daily file") {
    for (const std::string_view token :
         {"time_bnds", "nv", "sublocation", "sublocation_len"}) {
      CAPTURE(token);
      const io::FormatError e = write_error(
          dir, {daily("A", {0}, {v(1)}, meta(generic(token), "x", "m"))});
      CHECK(e.code == FormatErrc::invalid_variable_name);
      CHECK(e.subject == token);
    }
  }
  SECTION("the sum of a temperature means nothing") {
    for (const auto& m : {meta(Quantity::water_temperature, "t", "degC"),
                          meta(Quantity::air_temperature, "t", "degF"),
                          meta(generic("probe_temperature"), "t", "K")}) {
      const io::FormatError e =
          write_error(dir, {daily("A", {0}, {v(1)}, m, StatisticId::sum())});
      CHECK(e.code == FormatErrc::unsupported_statistic);
      CHECK(e.subject == "00006");
    }
  }
  SECTION("a standard deviation whose conversion has an offset") {
    const io::FormatError e = write_error(
        dir,
        {daily("A", {0}, {v(1)}, meta(Quantity::water_temperature, "t", "degF"),
               StatisticId::standard_deviation())});
    CHECK(e.code == FormatErrc::noncanonical_unit);
    CHECK(e.subject == "water_temperature");
    // The same statistic in the canonical unit, and the mean in degF, write.
    CHECK(write_daily(dir / "ok1.nc",
                      {daily("A", {0}, {v(1)},
                             meta(Quantity::water_temperature, "t", "degC"),
                             statistic("00009"))})
              .has_value());
    CHECK(write_daily(dir / "ok2.nc",
                      {daily("A", {0}, {v(41)},
                             meta(Quantity::water_temperature, "t", "degF"))})
              .has_value());
  }
  SECTION("the table writer's refusals follow") {
    const io::FormatError none =
        write_error(dir, {daily("A", {}, {}), daily("B", {}, {})});
    CHECK(none.code == FormatErrc::no_samples);
    const auto bad = io::validate_station_netcdf(
        Dailies{daily("A", {0}, {v(1)})}, {.title = ""});
    CHECK(format_error_of(bad).code == FormatErrc::bad_option);
    const io::FormatError unitless = write_error(
        dir, {daily("A", {0}, {v(1)}, meta(Quantity::discharge, "Discharge"))});
    CHECK(unitless.code == FormatErrc::noncanonical_unit);
  }
}

// ---- the round trip
// -----------------------------------------------------------------------------

TEST_CASE("the canonical daily files read back as written",
          "[io][station_nc][daily][read][roundtrip]") {
  const ScratchDir dir;
  for (const station_nc::CanonicalDaily& c : station_nc::all_daily()) {
    CAPTURE(c.name);
    const auto path = station_nc::write(c, dir.path());
    const auto read = must_read_daily(read_daily(path));
    CHECK(read.warnings.empty());
    CHECK(read.value.stations == c.stations);
    CHECK(read.value.origin.statistic == c.stations.front().data.statistic());
    CHECK(read.value.origin.version == io::station_nc_version);
  }
}

TEST_CASE("round trip: days at the edges, Dry, Missing, gaps, sublocations",
          "[io][station_nc][daily][read][roundtrip]") {
  const ScratchDir dir;
  SECTION("orthogonal") {
    const Dailies d{
        daily("A", {-max_day, -1, 0, max_day}, {dry, missing, v(-0.0), v(1)},
              discharge(), statistic("00008"), "Lock Chamber"),
        daily("B", {-max_day, -1, 0, max_day}, {v(2), v(3), v(4), v(5)},
              discharge(), statistic("00008"))};
    const auto read = round_trip(dir, d);
    CHECK(read.value.origin.layout == StationNcLayout::orthogonal);
    CHECK(read.value.stations == d);
  }
  SECTION("incomplete with an empty station") {
    const Dailies d{
        daily("A", {3, 10, 400}, {v(1), v(2), v(3)}),
        daily("B", {}, {}, discharge(), StatisticId::mean(), "Ünïcode 🌊"),
        daily("C", {-20000}, {missing})};
    const auto read = round_trip(dir, d);
    CHECK(read.value.origin.layout == StationNcLayout::incomplete);
    CHECK(read.value.stations == d);
  }
  SECTION("each statistic with a method") {
    for (const std::string_view code :
         {"00001", "00002", "00003", "00006", "00007", "00008", "00009"}) {
      CAPTURE(code);
      const Dailies d{
          daily("A", {0, 1}, {v(1), v(2)}, discharge(), statistic(code))};
      const auto read = round_trip(dir, d);
      CHECK(read.value.stations == d);
      CHECK(read.value.origin.statistic == statistic(code));
    }
  }
  SECTION("a generic quantity and its datum") {
    const Dailies d{daily("A", {0, 1}, {v(1), v(2)},
                          meta(generic("usgs_72279", ""), "Tidal elevation",
                               "ft", core::VerticalDatum::navd88),
                          StatisticId::mean())};
    CHECK(round_trip(dir, d).value.stations == d);
  }
}

namespace {

/// Random daily sets: 1-5 stations of one meta and statistic, on shared or
/// separate days, with values, Missing and Dry, some with a sublocation.
class RandomDailies {
 public:
  explicit RandomDailies(std::uint64_t seed) : rng_{seed} {}

  Dailies next() {
    constexpr std::array<std::string_view, 7> codes{
        "00001", "00002", "00003", "00006", "00007", "00008", "00009"};
    const StatisticId stat = statistic(codes[pick(codes.size())]);
    const std::size_t n = 1 + pick(5);
    const bool shared = pick(2) == 0;
    const std::vector<std::int64_t> common = days();
    Dailies out;
    for (std::size_t i = 0; i < n; ++i) {
      const std::vector<std::int64_t> axis = shared ? common : days();
      std::vector<core::Sample> samples;
      samples.reserve(axis.size());
      for (std::size_t j = 0; j < axis.size(); ++j) {
        samples.push_back(sample());
      }
      std::optional<std::string> sub;
      if (pick(3) == 0) {
        sub = "Sensor " + std::to_string(pick(1000));
      }
      out.push_back(daily("USGS-" + std::to_string(i), axis, std::move(samples),
                          discharge(), stat, std::move(sub)));
    }
    return out;
  }

 private:
  std::size_t pick(std::size_t n) {
    return std::uniform_int_distribution<std::size_t>{0, n - 1}(rng_);
  }
  std::vector<std::int64_t> days() {
    std::vector<std::int64_t> out;
    std::int64_t d = std::uniform_int_distribution<std::int64_t>{
        -1'000'000, 1'000'000}(rng_);
    const std::size_t n = pick(12);
    for (std::size_t j = 0; j < n; ++j) {
      d += 1 + static_cast<std::int64_t>(pick(3) == 0 ? pick(400) : 0);
      out.push_back(d);
    }
    return out;
  }
  core::Sample sample() {
    switch (pick(5)) {
      case 0:
        return missing;
      case 1:
        return dry;
      default:
        return v(std::uniform_real_distribution<double>{-1e6, 1e6}(rng_));
    }
  }

  std::mt19937_64 rng_;
};

}  // namespace

TEST_CASE("round trip: random daily sets of both layouts",
          "[io][station_nc][daily][read][roundtrip][property]") {
  const ScratchDir dir;
  RandomDailies sets{20261016};
  std::size_t orthogonal = 0;
  std::size_t incomplete = 0;
  std::size_t written = 0;
  for (int round = 0; round < 80; ++round) {
    CAPTURE(round);
    const Dailies d = sets.next();
    const auto path = dir / "random.nc";
    if (not io::validate_station_netcdf(d, {}).has_value()) {
      // Every station empty: nothing to write (no_samples).
      CHECK(format_error_of(io::validate_station_netcdf(d, {})).code ==
            FormatErrc::no_samples);
      continue;
    }
    must_write_daily(path, d);
    const auto read = must_read_daily(read_daily(path));
    CHECK(read.value.stations == d);
    ++written;
    (read.value.origin.layout == StationNcLayout::orthogonal ? orthogonal
                                                             : incomplete) += 1;
  }
  CHECK(written > 60);
  CHECK(orthogonal > 10);
  CHECK(incomplete > 10);
}

TEST_CASE("a selection reads those daily stations in its order",
          "[io][station_nc][daily][read]") {
  const ScratchDir dir;
  const Dailies d{
      daily("A", {0}, {v(1)}), daily("B", {1, 2}, {v(2), v(3)}),
      daily("C", {5}, {v(4)}, discharge(), StatisticId::mean(), "Headwater")};
  const auto path = dir / "s.nc";
  must_write_daily(path, d);
  const auto selection = core::StationSelection::make({2, 0}, 3);
  REQUIRE(selection.has_value());
  const auto read = must_read_daily(io::read_daily_station_netcdf(
      path, *selection, {}, {.padding = io::PaddingCheck::whole}));
  CHECK(read.value.stations == Dailies{d[2], d[0]});
  const auto other = core::StationSelection::make({0}, 2);
  REQUIRE(other.has_value());
  CHECK(format_error_of(io::read_daily_station_netcdf(path, *other, {})).code ==
        FormatErrc::station_count_mismatch);
}

// ---- days and instants are told apart
// ---------------------------------------------------------

TEST_CASE("a daily file is not instants, and instants are not days",
          "[io][station_nc][daily][read]") {
  const ScratchDir dir;
  const auto daily_path = dir / "d.nc";
  must_write_daily(daily_path, {daily("A", {0, 1}, {v(1), v(2)})});

  const io::FormatError instants = format_error_of(read_all(daily_path));
  CHECK(instants.code == FormatErrc::unsupported_cadence);
  CHECK(instants.subject == io::cadence_is_days);  // use the daily reader

  const auto catalog = io::inspect_station_netcdf(daily_path, {});
  REQUIRE(catalog.has_value());
  const io::V5Origin origin = v5_origin(catalog->value.origin);
  CHECK(origin.daily == io::DailyBasis{.statistic = StatisticId::mean()});
  CHECK(origin.version == io::station_nc_version);
  REQUIRE(catalog->value.stations.size() == 1);
  CHECK(catalog->value.stations[0].samples == 2);
  REQUIRE(catalog->value.schema.size() == 1);
  CHECK(catalog->value.schema[0] == discharge());

  const auto c = station_nc::orthogonal();
  const auto table_path = station_nc::write(c, dir.path());
  const io::FormatError days = daily_read_error(table_path);
  CHECK(days.code == FormatErrc::unsupported_cadence);
  CHECK(days.subject == io::cadence_is_instants);  // use the other reader
  const auto table_catalog = io::inspect_station_netcdf(table_path, {});
  REQUIRE(table_catalog.has_value());
  CHECK(not v5_origin(table_catalog->value.origin).daily);
}

TEST_CASE("a reader that does not know time_basis refuses a daily file",
          "[io][station_nc][daily][read]") {
  // What a 1.0 reader sees in a 1.1 daily file (SN 13): the bounds variable
  // over the sample dimension is no data variable it knows, so it refuses the
  // file instead of reading the days as instants at 00:00 UTC.
  const ScratchDir dir;
  for (const station_nc::CanonicalDaily& c :
       {station_nc::daily_orthogonal(), station_nc::daily_incomplete()}) {
    CAPTURE(c.name);
    const auto path = station_nc::write(c, dir.path());
    {
      mov::test::ncgen::Editor e{path};
      e.remove_att("time", "time_basis");
      e.text("", "metoceanviewer_format_version", "1.0");
    }
    const io::FormatError e = format_error_of(read_all(path));
    CHECK(e.code == FormatErrc::dimension_mismatch);
    CHECK(e.subject == "time_bnds");
  }
}

TEST_CASE("a 1.0 file reads as before", "[io][station_nc][read]") {
  const ScratchDir dir;
  const auto c = station_nc::incomplete();
  const auto path = station_nc::write(c, dir.path());
  {
    mov::test::ncgen::Editor e{path};
    e.text("", "metoceanviewer_format_version", "1.0");
  }
  const auto read = must_read(read_all(path));
  CHECK(read.warnings.empty());
  CHECK(read.value.table == c.table);
  CHECK(version_of(read.value) == io::StationNcVersion{.major = 1, .minor = 0});
}

// ---- the daily reader's refusals
// --------------------------------------------------------------

TEST_CASE("the daily reader's refusals",
          "[io][station_nc][daily][read][errors]") {
  const ScratchDir dir;
  const auto fresh = [&dir](std::string_view name, bool incomplete = false) {
    const auto path = dir / std::string{name};
    must_write_daily(
        path, incomplete ? Dailies{daily("A", {0, 1}, {v(1), v(2)}),
                                   daily("B", {4}, {v(3)}, discharge(),
                                         StatisticId::mean(), "Tailwater")}
                         : Dailies{daily("A", {0, 1}, {v(1), v(2)}),
                                   daily("B", {0, 1}, {v(3), v(4)}, discharge(),
                                         StatisticId::mean(), "Tailwater")});
    return path;
  };
  using mov::test::ncgen::Editor;
  SECTION("a time_basis this version does not know (SN 13: must refuse)") {
    const auto path = fresh("basis.nc");
    Editor{path}.text("time", "time_basis", "utc_instant");
    const io::FormatError e = daily_read_error(path);
    CHECK(e.code == FormatErrc::unsupported_cadence);
    CHECK(e.subject == "time:time_basis");
    // Not "use the other reader": no reader of this version reads it.
    CHECK(format_error_of(read_all(path)) == e);
    CHECK(format_error_of(io::inspect_station_netcdf(path, {})) == e);
  }
  SECTION("a daily file that declares 1.0") {
    const auto path = fresh("v10.nc");
    Editor{path}.text("", "metoceanviewer_format_version", "1.0");
    const io::FormatError e = daily_read_error(path);
    CHECK(e.code == FormatErrc::bad_version);
    CHECK(e.subject == "1.0");
  }
  SECTION("no time:bounds") {
    const auto path = fresh("nobounds.nc");
    Editor{path}.remove_att("time", "bounds");
    const io::FormatError e = daily_read_error(path);
    CHECK(e.code == FormatErrc::missing_attribute);
    CHECK(e.subject == "time:bounds");
  }
  SECTION("bounds that name no variable") {
    const auto path = fresh("nobnds.nc");
    Editor{path}.text("time", "bounds", "time_bounds");
    const io::FormatError e = daily_read_error(path);
    CHECK(e.code == FormatErrc::missing_variable);
    CHECK(e.subject == "time_bounds");
  }
  SECTION("bounds of the wrong shape") {
    for (const bool incomplete : {false, true}) {
      CAPTURE(incomplete);
      const auto path = fresh("shape.nc", incomplete);
      {
        Editor e{path};
        e.add_dim("three", 3);
        if (incomplete) {
          e.add_var("bad_bnds", NC_DOUBLE, {"station", "obs", "three"});
        } else {
          e.add_var("bad_bnds", NC_DOUBLE, {"time", "three"});
        }
        e.text("time", "bounds", "bad_bnds");
      }
      const io::FormatError e = daily_read_error(path);
      CHECK(e.code == FormatErrc::dimension_mismatch);
      CHECK(e.subject == "bad_bnds");
    }
    const auto path = fresh("flat.nc");
    {
      Editor e{path};
      e.add_var("flat_bnds", NC_DOUBLE, {"station"});
      e.text("time", "bounds", "flat_bnds");
    }
    CHECK(daily_read_error(path).code == FormatErrc::dimension_mismatch);
  }
  SECTION("a second data variable") {
    const auto path = fresh("two.nc");
    {
      Editor e{path};
      e.add_var("water_level", NC_DOUBLE, {"station", "time"});
      e.text("water_level", "units", "m");
    }
    const io::FormatError e = daily_read_error(path);
    CHECK(e.code == FormatErrc::unsupported_layout);
    CHECK(e.subject == "water_level");
  }
  SECTION("no statistic") {
    const auto path = fresh("nostat.nc");
    Editor{path}.remove_att("discharge", "usgs_statistic_id");
    const io::FormatError e = daily_read_error(path);
    CHECK(e.code == FormatErrc::missing_attribute);
    CHECK(e.subject == "discharge:usgs_statistic_id");
  }
  SECTION("a statistic that is no code, or has no method") {
    for (const std::string_view text : {"mean", "0003", "01250"}) {
      CAPTURE(text);
      const auto path = fresh("stat.nc");
      Editor{path}.text("discharge", "usgs_statistic_id", text);
      const io::FormatError e = daily_read_error(path);
      CHECK(e.code == FormatErrc::unsupported_statistic);
      CHECK(e.subject == text);
    }
  }
  SECTION("a newer minor version may name a statistic this reader cannot") {
    const auto path = fresh("newer.nc");
    {
      Editor e{path};
      e.text("discharge", "usgs_statistic_id", "01250");
      e.text("discharge", "cell_methods", "time: percentile");
      e.text("", "metoceanviewer_format_version", "1.7");
    }
    const auto read = must_read_daily(read_daily(path));
    CHECK(read.value.origin.statistic == statistic("01250"));
    CHECK(read.value.stations[0].data.statistic() == statistic("01250"));
    CHECK(read.warnings ==
          std::vector<io::Warning>{
              {.code = WarningCode::minor_newer, .subject = "1.7"}});
  }
  SECTION("cell_methods that disagree with the statistic") {
    for (const std::string_view text :
         {"time: maximum", "time: mean (interval: 1 day)", "", "time:mean"}) {
      CAPTURE(text);
      const auto path = fresh("cm.nc");
      Editor{path}.text("discharge", "cell_methods", text);
      const io::FormatError e = daily_read_error(path);
      CHECK(e.code == FormatErrc::inconsistent_metadata);
      CHECK(e.subject == "discharge:cell_methods");
    }
    const auto path = fresh("nocm.nc");
    Editor{path}.remove_att("discharge", "cell_methods");
    const io::FormatError absent = daily_read_error(path);
    CHECK(absent.code == FormatErrc::missing_attribute);
    CHECK(absent.subject == "discharge:cell_methods");
  }
  SECTION("a sublocation that is not one") {
    const auto path = fresh("sub.nc");
    Editor{path}.put_chars("sublocation", 1, " Tail");
    const io::FormatError e = daily_read_error(path);
    CHECK(e.code == FormatErrc::bad_encoding);
    CHECK(e.subject == "sublocation");
    CHECK(e.station == std::size_t{1});
    // inspect checks it too: it is no sample.
    CHECK(format_error_of(io::inspect_station_netcdf(path, {})).code ==
          FormatErrc::bad_encoding);
  }
  SECTION("hostile sublocation texts") {
    struct Case {
      std::string_view what;
      std::string bytes;
    };
    const std::array<Case, 4> cases{{
        {.what = "leading blank", .bytes = " Tailwater"},
        {.what = "129 bytes", .bytes = std::string(129, 'x')},
        {.what = "invalid UTF-8", .bytes = "Tail\xff\xfe"},
        {.what = "embedded NUL", .bytes = std::string{"Tail\0water", 10}},
    }};
    // A sublocation variable wide enough for every case; row 0 stays fill.
    const auto widened = [&](std::string_view bytes) {
      const auto path = fresh("hostile.nc");
      Editor e{path};
      e.rename_var("sublocation", "old_sublocation");
      e.add_dim("wide_len", 200);
      e.add_var("sublocation", NC_CHAR, {"station", "wide_len"});
      e.put_chars("sublocation", 1, bytes);
      return path;
    };
    for (const Case& c : cases) {
      CAPTURE(c.what);
      const io::FormatError e = daily_read_error(widened(c.bytes));
      CHECK(e.code == FormatErrc::bad_encoding);
      CHECK(e.subject == "sublocation");
      CHECK(e.station == std::size_t{1});
    }
    // 128 bytes is a sublocation.
    const auto read =
        must_read_daily(read_daily(widened(std::string(128, 'x'))));
    CHECK(not read.value.stations[0].sublocation);
    const auto longest = core::usgs::Sublocation::make(std::string(128, 'x'));
    REQUIRE(longest.has_value());
    CHECK(read.value.stations[1].sublocation == std::optional{*longest});
  }
  SECTION("a sublocation over other dimensions") {
    const auto path = fresh("subdims.nc");
    {
      Editor e{path};
      e.rename_var("sublocation", "old_sublocation");
      e.add_var("sublocation", NC_CHAR, {"station"});
    }
    const io::FormatError e = daily_read_error(path);
    CHECK(e.code == FormatErrc::dimension_mismatch);
    CHECK(e.subject == "sublocation");
  }
  SECTION("a day that is not 00:00") {
    for (const bool incomplete : {false, true}) {
      CAPTURE(incomplete);
      const auto path = fresh("noon.nc", incomplete);
      if (incomplete) {
        Editor{path}.put("time", {1, 0}, 4.5 * ms_per_day);
      } else {
        Editor{path}.put("time", {1}, 1.5 * ms_per_day);
      }
      const io::FormatError e = daily_read_error(path);
      CHECK(e.code == FormatErrc::time_not_midnight);
      CHECK(e.subject == "time");
      CHECK(e.station == (incomplete ? std::size_t{1} : std::size_t{0}));
      CHECK(e.index == (incomplete ? std::size_t{0} : std::size_t{1}));
    }
  }
  SECTION("no station file") {
    const auto path = dir / "probe.nc";
    mov::test::ncgen::make_ncdump_probe(path);
    CHECK(daily_read_error(path).code == FormatErrc::not_this_format);
  }
  SECTION("files of instants") {
    const io::FormatError v5 = daily_read_error(
        mov::test::station_nc::write(station_nc::registry(), dir.path()));
    CHECK(v5.code == FormatErrc::unsupported_cadence);
    CHECK(v5.subject == io::cadence_is_instants);
    const auto foreign = dir / "foreign.nc";
    mov::test::ncgen::make_cf(foreign, {});
    REQUIRE(read_all(foreign).has_value());
    CHECK(daily_read_error(foreign) ==
          io::FormatError{.code = FormatErrc::unsupported_cadence,
                          .subject = std::string{io::cadence_is_instants}});
    const auto legacy = dir / "legacy.nc";
    mov::test::ncgen::LegacyNc spec;
    spec.stations.push_back({.name = "A",
                             .id = "A",
                             .x = -90.0,
                             .y = 29.0,
                             .seconds = {0, 60},
                             .values = {1, 2},
                             .written = std::nullopt,
                             .units = "m",
                             .datum = "MLLW",
                             .fill = std::nullopt});
    mov::test::ncgen::make_legacy_nc(legacy, spec);
    REQUIRE(read_all(legacy).has_value());
    CHECK(daily_read_error(legacy) ==
          io::FormatError{.code = FormatErrc::unsupported_cadence,
                          .subject = std::string{io::cadence_is_instants}});
  }
}
