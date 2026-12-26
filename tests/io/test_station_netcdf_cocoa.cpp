// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Station output of the Cocoa model, read as the foreign CF file it is. The
// file is written here with netCDF-C in the layout of Cocoa's StationFile
// (docs/model-formats.md section 5); no Cocoa file is copied.

#include <netcdf.h>

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/quantity.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/units.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/scratch_dir.hpp"
#include "nc_raw.hpp"
#include "station_nc_support.hpp"

namespace {

using namespace mov::test::snc;  // NOLINT(google-build-using-namespace)
using mov::io::WarningCode;
using mov::test::ncgen::check;
using mov::test::ncgen::Raw;

struct CocoaVariable {
  const char* name;
  const char* standard_name;  // "": none is written
  const char* long_name;
  const char* units;
};

// What Cocoa can write for a station (OutputVariableRegistry), a scalar or
// the first component of each kind.
constexpr std::array<CocoaVariable, 9> variables{
    {{.name = "zeta",
      .standard_name = "sea_surface_height_above_geoid",
      .long_name = "Water surface elevation",
      .units = "m"},
     {.name = "ucx",
      .standard_name = "eastward_sea_water_velocity",
      .long_name = "water velocity, eastward component",
      .units = "m s-1"},
     {.name = "pressure",
      .standard_name = "air_pressure_at_mean_sea_level",
      .long_name = "Atmospheric pressure at mean sea level",
      .units = "Pa"},
     {.name = "wind_u",
      .standard_name = "eastward_wind",
      .long_name = "wind velocity, eastward component",
      .units = "m s-1"},
     {.name = "ice_concentration",
      .standard_name = "sea_ice_area_fraction",
      .long_name = "Sea ice concentration",
      .units = "1"},
     {.name = "water_level_correction",
      .standard_name = "",
      .long_name = "Data assimilation water level correction",
      .units = "m"},
     {.name = "wave_hs",
      .standard_name = "sea_surface_wave_significant_height",
      .long_name = "significant wave height Hm0",
      .units = "m"},
     {.name = "wave_dir",
      .standard_name = "sea_surface_wave_mean_from_direction",
      .long_name = "mean wave direction, clockwise from north",
      .units = "degrees"},
     {.name = "wave_tps",
      .standard_name =
          "sea_surface_wave_period_at_variance_spectral_density_maximum",
      .long_name = "smoothed intrinsic peak wave period",
      .units = "s"}}};

constexpr float cocoa_fill = -99999.0F;
constexpr std::size_t stations = 2;
constexpr std::size_t steps = 3;
constexpr std::size_t name_width = 13;

int define(const Raw& f, const CocoaVariable& v, const std::vector<int>& dims) {
  const int id = f.var(v.name, NC_FLOAT, dims);
  const std::array<std::size_t, 2> chunks{steps, stations};
  check(nc_def_var_chunking(f.id(), id, NC_CHUNKED, chunks.data()), "chunks");
  f.text(id, "long_name", v.long_name);
  if (not std::string_view{v.standard_name}.empty()) {
    f.text(id, "standard_name", v.standard_name);
  }
  f.text(id, "units", v.units);
  f.text(id, "coordinates", "time lat lon station_name");
  check(nc_put_att_float(f.id(), id, "_FillValue", NC_FLOAT, 1, &cocoa_fill),
        "_FillValue");
  f.text(id, "grid_mapping", "crs");
  check(nc_def_var_deflate(f.id(), id, 1, 1, 2), "deflate");
  return id;
}

int coordinate(const Raw& f, const char* name, const char* standard,
               const char* units, int station) {
  const int id = f.var(name, NC_DOUBLE, {station});
  f.text(id, "long_name", standard);
  f.text(id, "standard_name", standard);
  f.text(id, "units", units);
  return id;
}

/// Variable `c` at step `t` and station `s` is c + s / 4 + t, and the fill at
/// step 1 of station 0 (a dry station, or one outside the mesh).
void make_cocoa_nc(const std::filesystem::path& path) {
  Raw f{path};
  f.text(NC_GLOBAL, "Conventions", "CF-1.8");
  f.text(NC_GLOBAL, "featureType", "timeSeries");
  f.text(NC_GLOBAL, "title", "Cocoa Station Output");
  f.text(NC_GLOBAL, "source", "Cocoa");
  const int time_dim = f.dim("time", NC_UNLIMITED);
  const int station = f.dim("station", stations);
  const int name_strlen = f.dim("name_strlen", name_width);

  const int time = f.var("time", NC_DOUBLE, {time_dim});
  f.text(time, "long_name", "model time");
  f.text(time, "standard_name", "time");
  f.text(time, "units", "seconds since 1970-01-01 00:00:00");
  f.text(time, "axis", "T");
  f.text(time, "calendar", "standard");
  const int crs = f.var("crs", NC_INT, {});
  f.text(crs, "grid_mapping_name", "latitude_longitude");
  f.text(crs, "epsg_code", "EPSG:4326");
  const int names = f.var("station_name", NC_CHAR, {station, name_strlen});
  f.text(names, "long_name", "station name");
  f.text(names, "cf_role", "timeseries_id");
  const int lon = coordinate(f, "lon", "longitude", "degrees_east", station);
  const int lat = coordinate(f, "lat", "latitude", "degrees_north", station);
  const int depth =
      coordinate(f, "depth", "sea_floor_depth_below_geoid", "m", station);
  f.text(depth, "positive", "down");
  f.text(depth, "coordinates", "lat lon station_name");
  const double depth_fill = -99999.0;
  check(
      nc_put_att_double(f.id(), depth, "_FillValue", NC_DOUBLE, 1, &depth_fill),
      "_FillValue");
  std::vector<int> data;
  data.reserve(variables.size());
  for (const CocoaVariable& v : variables) {
    data.push_back(define(f, v, {time_dim, station}));
  }
  f.enddef();

  const std::string rows{"8729840\0\0\0\0\0\0Pensacola, FL",
                         stations * name_width};
  check(nc_put_var_text(f.id(), names, rows.c_str()), "station_name");
  const std::array<double, stations> lons{-87.21, -88.125};
  const std::array<double, stations> lats{30.5, 30.25};
  const std::array<double, stations> depths{depth_fill, 3.5};
  check(nc_put_var_double(f.id(), lon, lons.data()), "lon");
  check(nc_put_var_double(f.id(), lat, lats.data()), "lat");
  check(nc_put_var_double(f.id(), depth, depths.data()), "depth");
  const std::array<std::size_t, 2> start{0, 0};
  const std::array<std::size_t, 2> count{steps, stations};
  // 2020-04-28 00:00, 00:10, 00:20 UTC.
  const std::array<double, steps> times{1588032000.0, 1588032600.0,
                                        1588033200.0};
  check(nc_put_vara_double(f.id(), time, start.data(), count.data(),
                           times.data()),
        "time");
  for (std::size_t c = 0; c < data.size(); ++c) {
    std::array<float, steps * stations> block{};
    for (std::size_t t = 0; t < steps; ++t) {
      for (std::size_t s = 0; s < stations; ++s) {
        block.at((t * stations) + s) =
            (t == 1 and s == 0)
                ? cocoa_fill
                : static_cast<float>(c) + (0.25F * static_cast<float>(s)) +
                      static_cast<float>(t);
      }
    }
    check(nc_put_vara_float(f.id(), data[c], start.data(), count.data(),
                            block.data()),
          variables.at(c).name);
  }
  f.close();
}

}  // namespace

TEST_CASE("a Cocoa station file is a foreign CF file, with every variable",
          "[io][station_nc][foreign][cocoa]") {
  const mov::test::ScratchDir dir;
  make_cocoa_nc(dir / "stations.nc");
  const auto read = must_read(read_all(dir / "stations.nc"));
  const mov::core::StationTable& t = read.value.table;
  REQUIRE(t.size() == stations);
  REQUIRE(t.schema().size() == variables.size());

  // The one name Cocoa keeps is the station's id.
  const auto& second = t.station(mov::core::StationIndex{1});
  CHECK(second.id.view() == "Pensacola, FL");
  CHECK(second.location.lon() == -88.125);
  CHECK(second.location.lat() == 30.25);
  const auto times = t.times(mov::core::StationIndex{0});
  REQUIRE(times.size() == steps);
  CHECK(times[0] == ms(1588032000000));
  CHECK(times[2] == ms(1588033200000));

  for (std::size_t c = 0; c < variables.size(); ++c) {
    CAPTURE(variables.at(c).name);
    const mov::core::ColumnIndex column{c};
    const auto dry_one = t.column(mov::core::StationIndex{0}, column);
    CHECK(dry_one[0] == v(static_cast<double>(c)));
    CHECK(dry_one[1] == missing);  // dry or outside: the file does not say
    const auto wet = t.column(mov::core::StationIndex{1}, column);
    CHECK(wet[2] == v(static_cast<double>(c) + 2.25));
    CHECK(t.schema()[c].datum() == std::nullopt);
  }
  CHECK(count_of(read.warnings, WarningCode::unknown_quantity) == 0);
  CHECK(count_of(read.warnings, WarningCode::unrecognized_unit) == 0);
}

TEST_CASE("Cocoa's water level and pressure are the quantities of the gauges",
          "[io][station_nc][foreign][cocoa][regression]") {
  const mov::test::ScratchDir dir;
  make_cocoa_nc(dir / "stations.nc");
  const auto read = must_read(read_all(dir / "stations.nc"));
  const auto schema = read.value.table.schema();
  REQUIRE(schema.size() == variables.size());
  using mov::core::Quantity;
  using mov::core::QuantityId;
  CHECK(schema[0].quantity() == QuantityId{Quantity::water_level});
  CHECK(schema[0].unit() == unit("m"));
  CHECK(schema[1].quantity() == QuantityId{Quantity::current_u});
  CHECK(schema[2].quantity() == QuantityId{Quantity::air_pressure});
  CHECK(schema[2].unit() == unit("Pa"));
  CHECK(schema[3].quantity() == QuantityId{Quantity::wind_u});
  CHECK(mov::core::token(schema[4].quantity()) == "ice_concentration");
  CHECK(mov::core::token(schema[5].quantity()) == "water_level_correction");
  CHECK(schema[6].quantity() == QuantityId{Quantity::wave_height});
  CHECK(mov::core::token(schema[7].quantity()) == "wave_dir");
  CHECK(schema[8].quantity() == QuantityId{Quantity::wave_period_dominant});
}
