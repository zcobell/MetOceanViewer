// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The readers on files that ADCIRC itself wrote
// (tests/fixtures/io/adcirc_real/README.md). What is expected was not taken
// from our readers: the positions are typed from each run's fort.15, the
// values and times from ncdump or the text.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "adcirc_test_support.hpp"
#include "model_nc_support.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/core/vector_columns.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

using Catch::Matchers::WithinAbs;
using mov::core::Dry;
using mov::core::Epsg;
using mov::core::Missing;
using mov::core::Sample;
using mov::core::StationIndex;
using mov::core::StationSelection;
using mov::core::StationTable;
using mov::core::Time;
using mov::io::AdcircKind;
using mov::io::FileType;
using mov::io::Warning;
using mov::io::WarningCode;
using mov::test::sample;
using mov::test::samples_of;
using std::chrono::seconds;

// A station line of a fort.15.
struct Place {
  double lon;
  double lat;
  std::string_view name{};
};

constexpr std::array<Place, 8> galveston{
    {{.lon = -94.985000,
      .lat = 29.681700,
      .name = "Morgans Point, Barbours Cut ID:8770613"},
     {.lon = -94.390300, .lat = 29.594700, .name = "High Island ID:8770808"},
     {.lon = -94.513000, .lat = 29.515000, .name = "Rollover Pass ID:8770971"},
     {.lon = -94.918300,
      .lat = 29.480000,
      .name = "Eagle Point, Galveston Bay ID:8771013"},
     {.lon = -94.724800,
      .lat = 29.357300,
      .name = "Galveston Bay Entrance, North Jetty ID:8771341"},
     {.lon = -94.793300,
      .lat = 29.310000,
      .name = "Galveston Pier 21 ID:8771450"},
     {.lon = -94.897100,
      .lat = 29.302600,
      .name = "Galveston Railroad Bridge ID:8771486"},
     {.lon = -95.130800,
      .lat = 29.080600,
      .name = "San Luis Pass ID:8771972"}}};

constexpr std::array<Place, 5> shinnecock{
    {{.lon = -72.0576782709, .lat = 40.9902316949},
     {.lon = -72.0334145465, .lat = 40.8161166979},
     {.lon = -72.1790920237, .lat = 40.5298202509},
     {.lon = -72.7160596843, .lat = 40.6886296810},
     {.lon = -72.4688572711, .lat = 40.8305275090}}};

constexpr std::array<Place, 3> pamlico{{{.lon = -76.2784, .lat = 35.1735},
                                        {.lon = -76.0034, .lat = 35.2734},
                                        {.lon = -75.6808, .lat = 35.4799}}};
// The same as a station file, which ADCIRC reads with the ASCII output.
constexpr std::string_view pamlico_station_file =
    "3\n-76.2784,35.1735\n-76.0034,35.2734\n-75.6808,35.4799\n";

// One number of a file: record `time`, station `station`, both from 0.
struct Cell {
  std::size_t time;
  std::size_t station;
  std::size_t column;
  double value;
};

std::filesystem::path real(std::string_view name) {
  return mov::test::fixture("io/adcirc_real/" + std::string{name});
}

Time utc(std::string_view text) {
  const auto parsed = mov::core::parse_utc_datetime(text);
  REQUIRE(parsed.has_value());
  return *parsed;
}

// The value of a read, or the failure of the test.
template <class Result>
auto value_of(Result result) {
  INFO((result ? std::string{} : mov::test::what(result.error())));
  REQUIRE(result.has_value());
  return *std::move(result);
}

// Every station of a netCDF file, from the epoch in it.
mov::io::Read<StationTable> read_nc(std::string_view name, AdcircKind kind,
                                    std::size_t stations) {
  return value_of(
      mov::io::read_adcirc_netcdf(real(name),
                                  {.kind = kind,
                                   .cold_start = std::nullopt,
                                   .crs = Epsg::wgs84(),
                                   .stations = StationSelection::all(stations)},
                                  {}));
}

// A fort.15 has more digits than the single precision in which ADCIRC wrote
// the positions: 1e-5 degrees are about a metre.
void check_places(const StationTable& table, std::span<const Place> places) {
  REQUIRE(table.size() == places.size());
  for (const auto& [i, place] : std::views::zip(table.stations(), places)) {
    CAPTURE(i.value());
    const mov::core::FileStation& station = table.station(i);
    CHECK_THAT(station.location.lon(), WithinAbs(place.lon, 1e-5));
    CHECK_THAT(station.location.lat(), WithinAbs(place.lat, 1e-5));
    CHECK(station.name.view() == place.name);
  }
}

// `count` records, `step` apart, the first one step after `start`.
void check_times(const StationTable& table, Time start, seconds step,
                 std::int64_t count) {
  const std::vector<Time> expected =
      mov::core::to_vector(std::views::iota(std::int64_t{1}, count + 1) |
                           std::views::transform([=](std::int64_t k) {
                             return start + (k * step);
                           }));
  for (const StationIndex i : table.stations()) {
    CAPTURE(i.value());
    CHECK(std::ranges::equal(table.times(i), expected));
  }
}

void check_cells(const StationTable& table, std::span<const Cell> cells) {
  for (const Cell& cell : cells) {
    CAPTURE(cell.time, cell.station, cell.column);
    CHECK(samples_of(table, cell.station, cell.column).at(cell.time) ==
          sample(cell.value));
  }
}

// The columns as "token unit".
std::vector<std::string> columns_of(const StationTable& table) {
  return mov::core::to_vector(
      table.schema() | std::views::transform([](const auto& meta) {
        const auto unit = meta.unit().transform(
            [](const mov::core::Unit& u) { return mov::core::udunits(u); });
        return std::format("{} {}", mov::core::token(meta.quantity()),
                           unit.value_or("(no unit)"));
      }));
}

// Whether station `i` holds `value` and nothing else in column `k`.
bool holds_only(const StationTable& table, std::size_t i, std::size_t k,
                Sample value) {
  return std::ranges::all_of(samples_of(table, i, k),
                             [value](Sample s) { return s == value; });
}

// A serial run in longitude and latitude; -95 is no latitude, so the axes are
// certain. Stations 0, 1 and 6 are dry for the whole run.
const std::vector<Warning> galveston_warnings{
    {.code = WarningCode::station_axes_exchanged, .subject = {}, .count = 8},
    {.code = WarningCode::epoch_used,
     .subject = "seconds since 2016-09-16 00:00:00 UTC"}};
constexpr std::array<std::size_t, 3> galveston_dry{0, 1, 6};

}  // namespace

TEST_CASE("real ADCIRC netCDF: elevation of a serial run with dry stations",
          "[io][adcirc][netcdf][real]") {
  const auto read =
      read_nc("subgrid-serial/fort.61.nc", AdcircKind::elevation, 8);
  CHECK(read.warnings == galveston_warnings);
  CHECK(columns_of(read.value) == std::vector<std::string>{"water_level m"});
  check_places(read.value, galveston);
  check_times(read.value, utc("2016-09-16 00:00:00"), seconds{1800}, 48);
  check_cells(read.value,
              std::array<Cell, 5>{{{.time = 0,
                                    .station = 2,
                                    .column = 0,
                                    .value = -1.5965758580050784e-54},
                                   {.time = 0,
                                    .station = 7,
                                    .column = 0,
                                    .value = 1.7278667341384791e-07},
                                   {.time = 24,
                                    .station = 2,
                                    .column = 0,
                                    .value = 0.03835392874878585},
                                   {.time = 47,
                                    .station = 2,
                                    .column = 0,
                                    .value = 0.099804172470858543},
                                   {.time = 47,
                                    .station = 7,
                                    .column = 0,
                                    .value = 0.018047074996656493}}});
  for (const std::size_t i : galveston_dry) {
    CAPTURE(i);
    CHECK(holds_only(read.value, i, 0, Sample{Dry{}}));
  }
}

TEST_CASE("real ADCIRC netCDF: velocity is missing where the station is dry",
          "[io][adcirc][netcdf][real]") {
  const auto read =
      read_nc("subgrid-serial/fort.62.nc", AdcircKind::velocity, 8);
  CHECK(read.warnings == galveston_warnings);
  CHECK(columns_of(read.value) ==
        std::vector<std::string>{"current_u m s-1", "current_v m s-1"});
  check_places(read.value, galveston);
  check_times(read.value, utc("2016-09-16 00:00:00"), seconds{1800}, 48);
  check_cells(read.value,
              std::array<Cell, 4>{{{.time = 0,
                                    .station = 7,
                                    .column = 0,
                                    .value = 3.2875524180813175e-05},
                                   {.time = 0,
                                    .station = 7,
                                    .column = 1,
                                    .value = 6.409228777842461e-06},
                                   {.time = 47,
                                    .station = 7,
                                    .column = 0,
                                    .value = 0.09089013594962685},
                                   {.time = 47,
                                    .station = 7,
                                    .column = 1,
                                    .value = -0.02569041725435}}});
  for (const std::size_t i : galveston_dry) {
    CAPTURE(i);
    CHECK(holds_only(read.value, i, 0, Sample{Missing{}}));
    CHECK(holds_only(read.value, i, 1, Sample{Missing{}}));
  }
}

TEST_CASE("real ADCIRC netCDF: pressure of a serial run, axes by its centre",
          "[io][adcirc][netcdf][real]") {
  // -72 could be a latitude: only the centre (-72.43, 40.66) tells.
  const auto read =
      read_nc("nws30_wlcorrection/fort.71.nc", AdcircKind::pressure, 5);
  CHECK(
      read.warnings ==
      std::vector<Warning>{{.code = WarningCode::station_axes_judged_exchanged,
                            .subject = {},
                            .count = 5},
                           {.code = WarningCode::epoch_used,
                            .subject = "seconds since 2020-04-28 00:00:00"}});
  CHECK(columns_of(read.value) ==
        std::vector<std::string>{"air_pressure m H2O"});
  check_places(read.value, shinnecock);
  check_times(read.value, utc("2020-04-28 00:00:00"), seconds{180}, 960);
  check_cells(
      read.value,
      std::array<Cell, 4>{
          {{.time = 0, .station = 0, .column = 0, .value = 10.326197507252703},
           {.time = 0, .station = 4, .column = 0, .value = 10.326197486588294},
           {.time = 480, .station = 2, .column = 0, .value = 10.32612469538292},
           {.time = 959,
            .station = 4,
            .column = 0,
            .value = 10.326019161231338}}});
}

TEST_CASE("real ADCIRC netCDF: wind and correction of a parallel run",
          "[io][adcirc][netcdf][real]") {
  // The same stations as the pressure's, the axes as they are named.
  const std::vector<Warning> warnings{
      {.code = WarningCode::epoch_used,
       .subject = "seconds since 2020-04-28 00:00:00"}};
  SECTION("wind") {
    const auto read =
        read_nc("nws30_wlcorrection-parallel/fort.72.nc", AdcircKind::wind, 5);
    CHECK(read.warnings == warnings);
    CHECK(columns_of(read.value) ==
          std::vector<std::string>{"wind_u m s-1", "wind_v m s-1"});
    check_places(read.value, shinnecock);
    check_times(read.value, utc("2020-04-28 00:00:00"), seconds{180}, 960);
    check_cells(read.value,
                std::array<Cell, 4>{{{.time = 0,
                                      .station = 0,
                                      .column = 0,
                                      .value = -5.807251051025627e-05},
                                     {.time = 0,
                                      .station = 4,
                                      .column = 1,
                                      .value = -8.299438120360522e-06},
                                     {.time = 480,
                                      .station = 2,
                                      .column = 0,
                                      .value = -0.012719281515855814},
                                     {.time = 959,
                                      .station = 4,
                                      .column = 1,
                                      .value = -0.0015834020539711399}}});
  }
  SECTION("water level correction") {
    const auto read =
        read_nc("nws30_wlcorrection-parallel/dynamicWaterlevelCorrection.61.nc",
                AdcircKind::water_level_correction, 5);
    CHECK(read.warnings == warnings);
    CHECK(columns_of(read.value) ==
          std::vector<std::string>{"water_level_correction m"});
    check_places(read.value, shinnecock);
    check_times(read.value, utc("2020-04-28 00:00:00"), seconds{180}, 1440);
    check_cells(read.value,
                std::array<Cell, 4>{
                    {{.time = 0,
                      .station = 0,
                      .column = 0,
                      .value = 0.00012499241254563571},
                     {.time = 0, .station = 2, .column = 0, .value = 0.0},
                     {.time = 720,
                      .station = 4,
                      .column = 0,
                      .value = 0.14827975002072891},
                     {.time = 1439,
                      .station = 0,
                      .column = 0,
                      .value = 0.029998179010952572}}});
  }
}

TEST_CASE("real ADCIRC ASCII: the four outputs of one run",
          "[io][adcirc][ascii][real]") {
  struct Output {
    std::string_view name;
    AdcircKind kind;
    std::vector<std::string> columns;
    std::vector<Cell> cells;
  };
  const auto output =
      GENERATE(Output{.name = "apes/fort.61",
                      .kind = AdcircKind::elevation,
                      .columns = {"water_level m"},
                      .cells = {{.time = 0,
                                 .station = 0,
                                 .column = 0,
                                 .value = 4.2203374173E-004},
                                {.time = 8,
                                 .station = 2,
                                 .column = 0,
                                 .value = 2.6682962246E-003}}},
               Output{.name = "apes/fort.62",
                      .kind = AdcircKind::velocity,
                      .columns = {"current_u m s-1", "current_v m s-1"},
                      .cells = {{.time = 0,
                                 .station = 0,
                                 .column = 0,
                                 .value = -5.3107333321E-004},
                                {.time = 8,
                                 .station = 2,
                                 .column = 1,
                                 .value = 1.7565119482E-002}}},
               Output{.name = "apes/fort.71",
                      .kind = AdcircKind::pressure,
                      .columns = {"air_pressure m H2O"},
                      .cells = {{.time = 0,
                                 .station = 0,
                                 .column = 0,
                                 .value = 1.0326197757E+001},
                                {.time = 8,
                                 .station = 2,
                                 .column = 0,
                                 .value = 1.0326197757E+001}}},
               Output{.name = "apes/fort.72",
                      .kind = AdcircKind::wind,
                      .columns = {"wind_u m s-1", "wind_v m s-1"},
                      .cells = {{.time = 0,
                                 .station = 0,
                                 .column = 0,
                                 .value = 1.3126785257E-016},
                                {.time = 1,
                                 .station = 2,
                                 .column = 1,
                                 .value = -2.1060193393E+000},
                                {.time = 8,
                                 .station = 2,
                                 .column = 1,
                                 .value = 3.3803643157E+000}}});
  CAPTURE(output.name);
  const mov::test::ScratchDir dir;
  mov::test::write_bytes(dir / "stations.txt", pamlico_station_file);
  const auto read = value_of(mov::io::read_adcirc_ascii(
      real(output.name), dir / "stations.txt", Epsg::wgs84(),
      {.kind = output.kind,
       .cold_start = mov::test::cold_start(),
       .stations = StationSelection::all(3)},
      {}));
  CHECK(read.warnings.empty());
  CHECK(columns_of(read.value) == output.columns);
  check_places(read.value, pamlico);
  check_times(read.value, mov::test::cold_start(), seconds{18000}, 9);
  check_cells(read.value, output.cells);
}

TEST_CASE("real ADCIRC output: speed and direction of wind and current",
          "[io][adcirc][ascii][real]") {
  // From the numbers of the text: sqrt(u^2 + v^2), and the bearing by a
  // calculator.
  const mov::test::ScratchDir dir;
  mov::test::write_bytes(dir / "stations.txt", pamlico_station_file);
  const auto read = [&dir](std::string_view name, AdcircKind kind) {
    return mov::core::with_speed_and_direction(
        value_of(mov::io::read_adcirc_ascii(
                     real(name), dir / "stations.txt", Epsg::wgs84(),
                     {.kind = kind,
                      .cold_start = mov::test::cold_start(),
                      .stations = StationSelection::all(3)},
                     {}))
            .value);
  };
  const auto value = [](const StationTable& table, Cell at) {
    return samples_of(table, at.station, at.column)
        .at(at.time)
        .value()
        .value_or(-1.0);
  };
  SECTION("wind") {
    const StationTable wind = read("apes/fort.72", AdcircKind::wind);
    CHECK(columns_of(wind) == std::vector<std::string>{
                                  "wind_u m s-1", "wind_v m s-1",
                                  "wind_speed m s-1", "wind_direction degree"});
    // u is 1.3e-16 and v -0.608: from the north, which is 0 and not 360.
    check_cells(
        wind,
        std::array<Cell, 2>{
            {{.time = 0, .station = 0, .column = 2, .value = 6.0828653893E-001},
             {.time = 0, .station = 0, .column = 3, .value = 0.0}}});
  }
  SECTION("current") {
    const StationTable current = read("apes/fort.62", AdcircKind::velocity);
    CHECK(columns_of(current) ==
          std::vector<std::string>{"current_u m s-1", "current_v m s-1",
                                   "current_speed m s-1",
                                   "current_direction degree"});
    // u -5.3107333321E-004, v -1.3141036755E-004: to the west-southwest.
    for (const Cell& cell :
         {Cell{.time = 0, .station = 0, .column = 2, .value = 5.470900931e-4},
          Cell{.time = 0, .station = 0, .column = 3, .value = 256.101727766}}) {
      CAPTURE(cell.column);
      CHECK_THAT(value(current, cell),
                 Catch::Matchers::WithinRel(cell.value, 1e-9));
    }
  }
}

TEST_CASE("real ADCIRC netCDF: no speed where the station is dry",
          "[io][adcirc][netcdf][real]") {
  const StationTable table = mov::core::with_speed_and_direction(
      read_nc("subgrid-serial/fort.62.nc", AdcircKind::velocity, 8).value);
  REQUIRE(table.schema().size() == 4);
  for (const std::size_t i : galveston_dry) {
    CAPTURE(i);
    CHECK(holds_only(table, i, 2, Sample{Missing{}}));
    CHECK(holds_only(table, i, 3, Sample{Missing{}}));
  }
  CHECK(samples_of(table, 7, 2).at(47).is_value());
}

TEST_CASE("real ADCIRC output is recognized by its content",
          "[io][adcirc][detect][real]") {
  const auto [name, type] = GENERATE(table<std::string_view, FileType>(
      {{"subgrid-serial/fort.61.nc", FileType::adcirc_netcdf},
       {"subgrid-serial/fort.62.nc", FileType::adcirc_netcdf},
       {"nws30_wlcorrection/fort.71.nc", FileType::adcirc_netcdf},
       {"nws30_wlcorrection-parallel/fort.72.nc", FileType::adcirc_netcdf},
       {"nws30_wlcorrection-parallel/dynamicWaterlevelCorrection.61.nc",
        FileType::adcirc_netcdf},
       {"apes/fort.61", FileType::adcirc_ascii},
       {"apes/fort.62", FileType::adcirc_ascii},
       {"apes/fort.71", FileType::adcirc_ascii},
       {"apes/fort.72", FileType::adcirc_ascii}}));
  CAPTURE(name);
  CHECK(mov::io::file_type_of(value_of(mov::io::detect_file(real(name)))) ==
        type);
}

TEST_CASE("real ADCIRC output survives our station netCDF",
          "[io][adcirc][netcdf][station_nc][real]") {
  // The elevation: names with commas, dry stations, values from 1e-54 up.
  const StationTable table =
      read_nc("subgrid-serial/fort.61.nc", AdcircKind::elevation, 8).value;
  const mov::test::ScratchDir dir;
  const std::filesystem::path path = dir / "stations.nc";
  const auto written = value_of(mov::io::write_station_netcdf(
      path, table, {},
      std::chrono::sys_days{std::chrono::year{2026} / 12 / 26}));
  CHECK(written.warnings.empty());
  const auto back =
      value_of(mov::io::read_station_netcdf(path, mov::io::AllStations{}, {}));
  CHECK(back.warnings.empty());
  CHECK(back.value.table == table);
}
