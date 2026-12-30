// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "adcirc_test_support.hpp"
#include "model_fixtures.hpp"
#include "model_nc_support.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/core/vector_columns.hpp"
#include "mov/core/vector_series.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/detail/adcirc_schema.hpp"
#include "mov/io/detail/station_groups.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/must.hpp"

namespace {

using mov::core::ColumnIndex;
using mov::core::Dry;
using mov::core::Epsg;
using mov::core::Missing;
using mov::core::Sample;
using mov::core::StationIndex;
using mov::core::StationSelection;
using mov::core::StationTable;
using mov::core::Time;
using mov::io::AdcircKind;
using mov::io::AdcircNcRequest;
using mov::io::AxisOrder;
using mov::io::Cancelled;
using mov::io::FormatErrc;
using mov::io::ReadContext;
using mov::io::StopToken;
using mov::io::Warning;
using mov::io::WarningCode;
using mov::test::at_seconds;
using mov::test::cold_start;
using mov::test::format_error_of;
using mov::test::nc_error_in;
using mov::test::number;
using mov::test::sample;
using mov::test::samples_of;
using mov::test::warning_count;
using mov::test::ncgen::AdcircNc;
using mov::test::ncgen::DataType;
using mov::test::ncgen::TimeType;
using namespace std::string_literals;

constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();

// netCDF-C's default fill values (NC_FILL_DOUBLE / NC_FILL_FLOAT).
constexpr double default_fill = 9.9692099683868690e+36;

AdcircNcRequest request(AdcircKind kind, StationSelection stations,
                        std::optional<Time> start = cold_start(),
                        Epsg crs = Epsg::wgs84()) {
  return {.kind = kind,
          .cold_start = start,
          .crs = crs,
          .stations = std::move(stations)};
}

StationSelection everything(std::size_t n) { return StationSelection::all(n); }

StationSelection select(std::vector<std::size_t> indices, std::size_t of) {
  auto made = StationSelection::make(std::move(indices), of);
  REQUIRE(made.has_value());
  return *made;
}

// The table of a successful read, or the failure of the test.
mov::io::Read<StationTable> read_ok(const std::filesystem::path& path,
                                    const AdcircNcRequest& req,
                                    const ReadContext& ctx = {}) {
  auto read = mov::io::read_adcirc_netcdf(path, req, ctx);
  INFO((read ? std::string{} : mov::test::what(read.error())));
  REQUIRE(read.has_value());
  return *std::move(read);
}

// 100 c + 10 s + t / 4, the generator's default.
double plain(std::size_t t, std::size_t s, std::size_t c) {
  return 100.0 * static_cast<double>(c) + 10.0 * static_cast<double>(s) +
         0.25 * static_cast<double>(t);
}

AdcircNc zeta_spec() {
  AdcircNc spec;
  spec.variables = {"zeta"};
  return spec;
}

AdcircNc velocity_spec() {
  AdcircNc spec;
  spec.variables = {"u-vel", "v-vel"};
  return spec;
}

}  // namespace

// ---- the values
// ---------------------------------------------------------------

TEST_CASE("elevation: fill and -999 are Dry, -998.99 and -950 are values",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.value = [](std::size_t t, std::size_t s, std::size_t c) {
    if (s == 0) {
      constexpr std::array<double, 5> column{-99999.0, -999.0, -998.99, -950.0,
                                             not_a_number};
      return column.at(t);
    }
    return plain(t, s, c);
  };
  make_adcirc_nc(dir / "fort.61.nc", spec);

  const auto read = read_ok(dir / "fort.61.nc",
                            request(AdcircKind::elevation, everything(3)));
  const StationTable& table = read.value;
  REQUIRE(table.size() == 3);
  CHECK(samples_of(table, 0, 0) ==
        std::vector<Sample>{Dry{}, Dry{}, sample(-998.99), sample(-950.0),
                            Missing{}});
  CHECK(samples_of(table, 1, 0) ==
        std::vector<Sample>{sample(10.0), sample(10.25), sample(10.5),
                            sample(10.75), sample(11.0)});
  // The NaN is counted; the fill and the -999 are no warning (Dry is a value).
  CHECK(warning_count(read.warnings, WarningCode::nonfinite_masked) == 1);
  CHECK(warning_count(read.warnings, WarningCode::epoch_used) == 0);

  // One shared axis, 600 s apart from the cold start.
  REQUIRE(table.schema().size() == 1);
  CHECK(mov::core::token(table.schema()[0].quantity()) == "water_level");
  CHECK(table.schema()[0].unit() ==
        std::optional<mov::core::Unit>{mov::core::LengthUnit::meter});
  const auto times = table.times(StationIndex{0});
  REQUIRE(times.size() == 5);
  for (std::size_t t = 0; t < 5; ++t) {
    CHECK(times[t] == at_seconds(600.0 * static_cast<double>(t + 1)));
  }
  CHECK(table.single_axis());
}

TEST_CASE("the stations: ids, empty names, positions, source",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  make_adcirc_nc(dir / "fort.61.nc", zeta_spec());
  const auto read = read_ok(dir / "fort.61.nc",
                            request(AdcircKind::elevation, everything(3)));
  for (std::size_t s = 0; s < 3; ++s) {
    const auto& station = read.value.station(StationIndex{s});
    CHECK(station.id.view() == std::to_string(s));
    CHECK(station.name.empty());  // no station_name: no names
    CHECK(station.location.lon() == -90.0 - 0.5 * static_cast<double>(s));
    CHECK(station.location.lat() == 29.0 - static_cast<double>(s));
    CHECK(station.source == mov::core::DataSource::adcirc);
    CHECK(not(station.native.has_value()));
  }
}

TEST_CASE("float variables read as the float values (B4)",
          "[io][adcirc][netcdf][regression][B4]") {
  // v4 read the fill value into a double through a float variable's
  // nc_inq_var_fill and the data through an untyped nc_get_vara: garbage.
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.type = DataType::float32;
  spec.value = [](std::size_t t, std::size_t s, std::size_t) {
    if (s == 0 and t == 0) {
      return -99999.0;
    }
    return 0.1 * static_cast<double>(1 + s + t);
  };
  make_adcirc_nc(dir / "fort.61.nc", spec);
  const auto read = read_ok(dir / "fort.61.nc",
                            request(AdcircKind::elevation, everything(3)));
  const auto widen = [](double v) {
    return static_cast<double>(static_cast<float>(v));
  };
  CHECK(samples_of(read.value, 0, 0)[0] == Sample{Dry{}});
  CHECK(samples_of(read.value, 0, 0)[1] == sample(widen(0.1 * 2.0)));
  CHECK(samples_of(read.value, 2, 0)[4] == sample(widen(0.1 * 7.0)));
  // Exactly the float, widened: not the double 0.7.
  CHECK(samples_of(read.value, 2, 0)[4] != sample(0.1 * 7.0));
}

TEST_CASE("the library's default fill is Missing, not Dry",
          "[io][adcirc][netcdf]") {
  // No _FillValue attribute: the fill is netCDF-C's 9.97e36, which v4 never
  // masked.
  const mov::test::ScratchDir dir;
  for (const DataType type : {DataType::float64, DataType::float32}) {
    AdcircNc spec = zeta_spec();
    spec.type = type;
    spec.fill = std::nullopt;
    spec.value = [](std::size_t t, std::size_t s, std::size_t c) {
      return (s == 1 and t == 2) ? default_fill : plain(t, s, c);
    };
    make_adcirc_nc(dir / "default.nc", spec);
    const auto read = read_ok(dir / "default.nc",
                              request(AdcircKind::elevation, everything(3)));
    CHECK(samples_of(read.value, 1, 0)[2] == Sample{Missing{}});
    CHECK(samples_of(read.value, 1, 0)[3] == sample(10.75));
  }
}

TEST_CASE("velocity: a fill in either component empties both (N7)",
          "[io][adcirc][netcdf][regression][N7]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = velocity_spec();
  spec.value = [](std::size_t t, std::size_t s, std::size_t c) {
    if (s != 0) {
      return plain(t, s, c);
    }
    switch (t) {
      case 0:
        return c == 0 ? -99999.0 : 0.5;  // u fill
      case 1:
        return c == 1 ? -99999.0 : 0.5;  // v fill
      case 2:
        return c == 0 ? not_a_number : 0.5;  // u is NaN: only u is lost
      case 3:
        return c == 0 ? 0.049298094833 : 0.012227184139;
      default:
        return c == 0 ? -999.0 : 0.5;  // -999 is fill
    }
  };
  make_adcirc_nc(dir / "fort.62.nc", spec);
  const auto read =
      read_ok(dir / "fort.62.nc", request(AdcircKind::velocity, everything(3)));
  const StationTable& table = read.value;
  REQUIRE(table.schema().size() == 2);
  CHECK(mov::core::token(table.schema()[0].quantity()) == "current_u");
  CHECK(mov::core::token(table.schema()[1].quantity()) == "current_v");
  CHECK(samples_of(table, 0, 0) ==
        std::vector<Sample>{Missing{}, Missing{}, Missing{},
                            sample(0.049298094833), Missing{}});
  CHECK(samples_of(table, 0, 1) ==
        std::vector<Sample>{Missing{}, Missing{}, sample(0.5),
                            sample(0.012227184139), Missing{}});
  // Parity with the ASCII reader's B1 test: the magnitude is the hypotenuse;
  // v4 printed (u^2 + v^2)^2 = 6.66e-6.
  const auto vector = mov::core::vector_series(table, StationIndex{0},
                                               ColumnIndex{0}, ColumnIndex{1});
  REQUIRE(vector.has_value());
  const auto speed = vector->magnitude();
  CHECK(speed.samples()[0] == Sample{Missing{}});
  CHECK(number(speed.samples()[3]) == Catch::Approx(0.0507918).epsilon(1e-6));
  CHECK(warning_count(read.warnings, WarningCode::nonfinite_masked) == 1);
}

TEST_CASE("pressure and wind: values at or below -999 are Missing, not Dry",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc pressure;
  pressure.variables = {"pressure"};
  pressure.value = [](std::size_t t, std::size_t s, std::size_t) {
    return (s == 0 and t == 0) ? -99999.0 : 10.0 + static_cast<double>(t);
  };
  make_adcirc_nc(dir / "fort.71.nc", pressure);
  const auto p =
      read_ok(dir / "fort.71.nc", request(AdcircKind::pressure, everything(3)));
  CHECK(samples_of(p.value, 0, 0)[0] == Sample{Missing{}});
  CHECK(samples_of(p.value, 0, 0)[1] == sample(11.0));
  CHECK(mov::core::token(p.value.schema()[0].quantity()) == "air_pressure");

  AdcircNc wind;
  wind.variables = {"windx", "windy"};
  make_adcirc_nc(dir / "fort.72.nc", wind);
  const auto w =
      read_ok(dir / "fort.72.nc", request(AdcircKind::wind, everything(3)));
  CHECK(mov::core::token(w.value.schema()[0].quantity()) == "wind_u");
  CHECK(mov::core::token(w.value.schema()[1].quantity()) == "wind_v");
  CHECK(samples_of(w.value, 1, 1)[2] == sample(110.5));
}

TEST_CASE("packed data and missing_value", "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec;
  spec.variables = {"pressure"};
  spec.type = DataType::int16;
  spec.fill = -32767;
  spec.scale_factor = 0.5;
  spec.add_offset = 10.0;
  spec.value = [](std::size_t t, std::size_t s, std::size_t) {
    if (s == 0 and t == 1) {
      return -32767.0;
    }
    return 2.0 * static_cast<double>(t) + static_cast<double>(s);
  };
  make_adcirc_nc(dir / "packed.nc", spec);
  const auto read =
      read_ok(dir / "packed.nc", request(AdcircKind::pressure, everything(3)));
  // Stored values are unpacked after masking: stored * 0.5 + 10.
  CHECK(samples_of(read.value, 0, 0) ==
        std::vector<Sample>{sample(10.0), Missing{}, sample(12.0), sample(13.0),
                            sample(14.0)});
  CHECK(samples_of(read.value, 1, 0)[0] == sample(10.5));

  AdcircNc marked;
  marked.variables = {"pressure"};
  marked.missing_value = -1.0;
  marked.value = [](std::size_t t, std::size_t, std::size_t) {
    return t == 2 ? -1.0 : 5.0;
  };
  make_adcirc_nc(dir / "marked.nc", marked);
  const auto m =
      read_ok(dir / "marked.nc", request(AdcircKind::pressure, everything(3)));
  CHECK(samples_of(m.value, 0, 0)[2] == Sample{Missing{}});
  CHECK(samples_of(m.value, 0, 0)[1] == sample(5.0));
}

TEST_CASE("integer data of every width is unpacked after masking",
          "[io][adcirc][netcdf]") {
  struct Width {
    DataType type;
    double fill;
  };
  const mov::test::ScratchDir dir;
  for (const Width w : {Width{.type = DataType::int8, .fill = -100.0},
                        Width{.type = DataType::int16, .fill = -32767.0},
                        Width{.type = DataType::int32, .fill = -99999.0}}) {
    AdcircNc spec;
    spec.variables = {"pressure"};
    spec.type = w.type;
    spec.fill = w.fill;
    spec.scale_factor = 0.5;
    spec.add_offset = 10.0;
    spec.value = [fill = w.fill](std::size_t t, std::size_t s, std::size_t) {
      return (s == 0 and t == 1) ? fill : static_cast<double>(t);
    };
    make_adcirc_nc(dir / "ints.nc", spec);
    const auto read =
        read_ok(dir / "ints.nc", request(AdcircKind::pressure, everything(3)));
    CHECK(samples_of(read.value, 0, 0) ==
          std::vector<Sample>{sample(10.0), Missing{}, sample(11.0),
                              sample(11.5), sample(12.0)});
    CHECK(samples_of(read.value, 1, 0)[1] == sample(10.5));
  }
}

TEST_CASE("data that is 64-bit or unsigned is refused",
          "[io][adcirc][netcdf]") {
  // No silent all-Missing column: a double cannot hold every 64-bit value,
  // and the wrapper reads no unsigned types.
  const mov::test::ScratchDir dir;
  for (const DataType type : {DataType::int64, DataType::uint8}) {
    AdcircNc spec = zeta_spec();
    spec.type = type;
    spec.fill = std::nullopt;
    make_adcirc_nc(dir / "refused.nc", spec);
    const auto read = mov::io::read_adcirc_netcdf(
        dir / "refused.nc", request(AdcircKind::elevation, everything(3)), {});
    REQUIRE(not(read.has_value()));
    const auto* error = nc_error_in(read.error());
    REQUIRE(error != nullptr);
    CHECK(error->status ==
          mov::io::NcStatus{mov::io::WrapperFault::type_mismatch});
    CHECK(error->object == "zeta");
  }
}

// ---- station names
// ----------------------------------------------------------------

TEST_CASE(
    "station_name: cut at the first NUL, simplified, stride from the file",
    "[io][adcirc][netcdf][regression][B11]") {
  // The legacy fixtures have name_len 50; v4's DFlow reader hard-coded 200.
  const mov::test::ScratchDir dir;
  for (const std::size_t name_len : {10U, 50U, 300U}) {
    AdcircNc spec = zeta_spec();
    spec.name_len = name_len;
    spec.station_names = {"Alpha"s + '\0' + "junk", " B  C "s, ""s};
    make_adcirc_nc(dir / "names.nc", spec);
    const auto read = read_ok(dir / "names.nc",
                              request(AdcircKind::elevation, everything(3)));
    CHECK(read.value.station(StationIndex{0}).name.view() == "Alpha");
    CHECK(read.value.station(StationIndex{1}).name.view() == "B C");
    CHECK(read.value.station(StationIndex{2}).name.empty());
    CHECK(read.warnings.empty());
  }
}

TEST_CASE("station_name: bytes that are not UTF-8 are replaced, with a warning",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.station_names = {"ab\xE9"s, "ok"s, "x\xFF\xFE"s};
  make_adcirc_nc(dir / "names.nc", spec);
  const auto read =
      read_ok(dir / "names.nc", request(AdcircKind::elevation, everything(3)));
  CHECK(read.value.station(StationIndex{0}).name.view() == "ab\xEF\xBF\xBD");
  CHECK(read.value.station(StationIndex{1}).name.view() == "ok");
  CHECK(warning_count(read.warnings, WarningCode::invalid_utf8_replaced) == 2);
}

// ---- which file is it
// -------------------------------------------------------------------

TEST_CASE("kinds: partner variables and the files that are not ADCIRC's",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  const auto inspect = [&](const std::string& name) {
    return mov::io::inspect_adcirc_netcdf(dir / name, {.crs = Epsg::wgs84()},
                                          {});
  };
  SECTION("u-vel without v-vel") {
    AdcircNc spec;
    spec.variables = {"u-vel"};
    make_adcirc_nc(dir / "a.nc", spec);
    CHECK(format_error_of(inspect("a.nc")).code ==
          FormatErrc::partner_variable_missing);
    const auto read = mov::io::read_adcirc_netcdf(
        dir / "a.nc", request(AdcircKind::velocity, everything(3)), {});
    CHECK(format_error_of(read).code == FormatErrc::partner_variable_missing);
    CHECK(format_error_of(read).subject == "v-vel");
  }
  SECTION("windx without windy") {
    AdcircNc spec;
    spec.variables = {"windx"};
    make_adcirc_nc(dir / "a.nc", spec);
    CHECK(format_error_of(inspect("a.nc")).code ==
          FormatErrc::partner_variable_missing);
  }
  SECTION("a lone v-vel is another kind of file") {
    AdcircNc spec;
    spec.variables = {"v-vel"};
    make_adcirc_nc(dir / "a.nc", spec);
    CHECK(format_error_of(inspect("a.nc")).code == FormatErrc::not_this_format);
  }
  SECTION("no data variable") {
    AdcircNc spec;
    spec.variables = {"salinity"};
    make_adcirc_nc(dir / "a.nc", spec);
    CHECK(format_error_of(inspect("a.nc")).code ==
          FormatErrc::missing_variable);
  }
  SECTION("the request names a kind the file does not have") {
    make_adcirc_nc(dir / "a.nc", zeta_spec());
    const auto read = mov::io::read_adcirc_netcdf(
        dir / "a.nc", request(AdcircKind::pressure, everything(3)), {});
    CHECK(format_error_of(read).code == FormatErrc::missing_variable);
    CHECK(format_error_of(read).subject == "pressure");
  }
  SECTION("no model attribute, or another model") {
    AdcircNc spec = zeta_spec();
    spec.model = std::nullopt;
    make_adcirc_nc(dir / "a.nc", spec);
    CHECK(format_error_of(inspect("a.nc")).code == FormatErrc::not_this_format);
    spec.model = "FVCOM";
    make_adcirc_nc(dir / "b.nc", spec);
    CHECK(format_error_of(inspect("b.nc")).code == FormatErrc::not_this_format);
    const auto read = mov::io::read_adcirc_netcdf(
        dir / "b.nc", request(AdcircKind::elevation, everything(3)), {});
    CHECK(format_error_of(read).code == FormatErrc::not_this_format);
  }
  SECTION("missing dimensions and variables") {
    AdcircNc spec = zeta_spec();
    spec.write_coordinates = false;
    make_adcirc_nc(dir / "a.nc", spec);
    const auto result = inspect("a.nc");
    CHECK(format_error_of(result).code == FormatErrc::missing_variable);
    CHECK(format_error_of(result).subject == "x");
    spec.write_coordinates = true;
    spec.write_time = false;
    make_adcirc_nc(dir / "b.nc", spec);
    const auto no_time = inspect("b.nc");
    CHECK(format_error_of(no_time).code == FormatErrc::missing_variable);
    CHECK(format_error_of(no_time).subject == "time");
  }
  SECTION("a file that is not netCDF, and one that is not there") {
    mov::test::write_bytes(dir / "text.nc", "not netCDF");
    const auto text = inspect("text.nc");
    REQUIRE(not(text.has_value()));
    CHECK(nc_error_in(text.error()) != nullptr);
    const auto absent = inspect("absent.nc");
    REQUIRE(not(absent.has_value()));
    CHECK(nc_error_in(absent.error()) != nullptr);
  }
}

TEST_CASE(
    "dimensions are found by name and variables matched by identity (B12)",
    "[io][adcirc][netcdf][regression][B12]") {
  // v4 mapped a missing name to dimension 0 and compared positions.
  const mov::test::ScratchDir dir;
  SECTION("`time` is not dimension 0") {
    AdcircNc spec = zeta_spec();
    spec.station_dim_first = true;
    make_adcirc_nc(dir / "a.nc", spec);
    const auto read =
        read_ok(dir / "a.nc", request(AdcircKind::elevation, everything(3)));
    CHECK(samples_of(read.value, 2, 0)[4] == sample(21.0));
    CHECK(read.value.times(StationIndex{0}).size() == 5);
  }
  SECTION("data over (station, time) is not (time, station)") {
    AdcircNc spec = zeta_spec();
    spec.transposed_data = true;
    make_adcirc_nc(dir / "a.nc", spec);
    const auto read = mov::io::read_adcirc_netcdf(
        dir / "a.nc", request(AdcircKind::elevation, everything(3)), {});
    CHECK(format_error_of(read).code == FormatErrc::dimension_mismatch);
    CHECK(format_error_of(read).subject == "zeta");
  }
}

// ---- the clock
// ----------------------------------------------------------------------------

TEST_CASE("cold start: given, or the epoch of time:units with a warning",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.time_units = "seconds since 2011-02-03 04:05:06";
  make_adcirc_nc(dir / "a.nc", spec);
  const Time epoch =
      mov::core::parse_utc_datetime("2011-02-03 04:05:06").value();

  SECTION("no cold start: the file's epoch, and the warning says so") {
    const auto read =
        read_ok(dir / "a.nc",
                request(AdcircKind::elevation, everything(3), std::nullopt));
    CHECK(read.value.times(StationIndex{0})[0] ==
          epoch + std::chrono::seconds{600});
    const auto* warning =
        mov::test::find_warning(read.warnings, WarningCode::epoch_used);
    REQUIRE(warning != nullptr);
    CHECK(warning->subject == "seconds since 2011-02-03 04:05:06");
  }
  SECTION("a cold start wins, and the warning says the file disagrees") {
    const auto read =
        read_ok(dir / "a.nc", request(AdcircKind::elevation, everything(3)));
    CHECK(read.value.times(StationIndex{0})[0] == at_seconds(600.0));
    CHECK(warning_count(read.warnings, WarningCode::epoch_used) == 0);
    const auto* differs =
        mov::test::find_warning(read.warnings, WarningCode::cold_start_differs);
    REQUIRE(differs != nullptr);
    CHECK(differs->subject == "seconds since 2011-02-03 04:05:06");
  }
  SECTION("a cold start within a second of the file's epoch is the same") {
    const auto agrees =
        read_ok(dir / "a.nc", request(AdcircKind::elevation, everything(3),
                                      epoch + std::chrono::milliseconds{900}));
    CHECK(warning_count(agrees.warnings, WarningCode::cold_start_differs) == 0);
    const auto late =
        read_ok(dir / "a.nc", request(AdcircKind::elevation, everything(3),
                                      epoch + std::chrono::milliseconds{1100}));
    CHECK(warning_count(late.warnings, WarningCode::cold_start_differs) == 1);
  }
}

TEST_CASE("cold start: the unit of time:units is honoured when it is used",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.time_units = "minutes since 2010-01-01 00:00:00";
  spec.times = {10, 20, 30, 40, 50};
  make_adcirc_nc(dir / "a.nc", spec);
  const auto read = read_ok(dir / "a.nc", request(AdcircKind::elevation,
                                                  everything(3), std::nullopt));
  CHECK(read.value.times(StationIndex{0})[0] == at_seconds(600.0));
  CHECK(read.value.times(StationIndex{0})[4] == at_seconds(3000.0));
}

TEST_CASE("cold start: NCDATE placeholders need a cold start",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  const auto required = [&](std::optional<std::string> units) {
    AdcircNc spec = zeta_spec();
    spec.time_units = std::move(units);
    make_adcirc_nc(dir / "a.nc", spec);
    return mov::io::read_adcirc_netcdf(
        dir / "a.nc",
        request(AdcircKind::elevation, everything(3), std::nullopt), {});
  };
  // What the legacy fixtures carry, a zero date, no date, and no attribute.
  for (const char* placeholder :
       {"seconds since Met", "seconds since 0000-00-00 00:00:00",
        "seconds since", "banana", ""}) {
    const auto result = required(std::string{placeholder});
    CHECK(format_error_of(result).code == FormatErrc::cold_start_required);
  }
  CHECK(format_error_of(required(std::nullopt)).code ==
        FormatErrc::cold_start_required);
  // The same file reads with a cold start.
  AdcircNc spec = zeta_spec();
  spec.time_units = "seconds since Met";
  make_adcirc_nc(dir / "b.nc", spec);
  CHECK(mov::io::read_adcirc_netcdf(
            dir / "b.nc", request(AdcircKind::elevation, everything(3)), {})
            .has_value());
}

TEST_CASE("cold start: a standard-calendar epoch before 1582 is refused",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.time_units = "seconds since 1500-01-01 00:00:00";
  make_adcirc_nc(dir / "a.nc", spec);
  const auto read = mov::io::read_adcirc_netcdf(
      dir / "a.nc", request(AdcircKind::elevation, everything(3), std::nullopt),
      {});
  CHECK(format_error_of(read).code == FormatErrc::unsupported_calendar);
}

TEST_CASE("cold start: the calendar of time is checked when the units are used",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.time_units = "seconds since 2011-02-03 04:05:06.00049";
  SECTION("a calendar that is not reproduced") {
    spec.time_calendar = "360_day";
    make_adcirc_nc(dir / "a.nc", spec);
    const auto read = mov::io::read_adcirc_netcdf(
        dir / "a.nc",
        request(AdcircKind::elevation, everything(3), std::nullopt), {});
    CHECK(format_error_of(read).code == FormatErrc::unsupported_calendar);
    CHECK(format_error_of(read).subject == "time:calendar");
    // A cold start makes the calendar of the file irrelevant.
    CHECK(mov::io::read_adcirc_netcdf(
              dir / "a.nc", request(AdcircKind::elevation, everything(3)), {})
              .has_value());
  }
  SECTION("a calendar that is, and digits beyond the millisecond") {
    spec.time_calendar = "proleptic_gregorian";
    make_adcirc_nc(dir / "a.nc", spec);
    const auto req =
        request(AdcircKind::elevation, everything(3), std::nullopt);
    const auto read = read_ok(dir / "a.nc", req);
    CHECK(warning_count(read.warnings, WarningCode::time_precision_dropped) ==
          1);
    CHECK(warning_count(read.warnings, WarningCode::epoch_used) == 1);
    const auto inspected = mov::io::inspect_adcirc_netcdf(
        dir / "a.nc", {.crs = Epsg::wgs84()}, {});
    REQUIRE(inspected.has_value());
    CHECK(warning_count(inspected->warnings,
                        WarningCode::time_precision_dropped) == 1);
  }
}

TEST_CASE("time: masked, out of range and non-increasing values are errors",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  const auto failing = [&] {
    make_adcirc_nc(dir / "a.nc", spec);
    return mov::io::read_adcirc_netcdf(
        dir / "a.nc", request(AdcircKind::elevation, everything(3)), {});
  };
  SECTION("a repeated time") {
    spec.times = {600, 1200, 1200, 1800, 2400};
    const auto read = failing();
    CHECK(format_error_of(read).code == FormatErrc::time_not_increasing);
    CHECK(format_error_of(read).index == 2U);
  }
  SECTION("a time that goes back (a hot start)") {
    spec.times = {600, 1200, 1800, 900, 2400};
    const auto read = failing();
    CHECK(format_error_of(read).code == FormatErrc::time_not_increasing);
    CHECK(format_error_of(read).index == 3U);
  }
  SECTION("a time that is the fill value") {
    spec.times = {600, 1200, 1800, -1, 2400};
    spec.time_fill = -1;
    const auto read = failing();
    CHECK(format_error_of(read).code == FormatErrc::time_missing);
    CHECK(format_error_of(read).index == 3U);
  }
  SECTION("a time that is NaN") {
    spec.times = {600, not_a_number, 1800, 2400, 3000};
    const auto read = failing();
    CHECK(format_error_of(read).code == FormatErrc::time_missing);
    CHECK(format_error_of(read).index == 1U);
  }
  SECTION("a time beyond what a double of milliseconds holds") {
    spec.times = {600, 1200, 1800, 1e300, 2400};
    const auto read = failing();
    CHECK(format_error_of(read).code == FormatErrc::time_out_of_range);
    CHECK(format_error_of(read).index == 3U);
  }
  SECTION("a 64-bit integer time reads") {
    spec.time_type = TimeType::int64;
    make_adcirc_nc(dir / "a.nc", spec);
    const auto read =
        read_ok(dir / "a.nc", request(AdcircKind::elevation, everything(3)));
    CHECK(read.value.times(StationIndex{0})[4] == at_seconds(3000.0));
  }
}

// ---- the selection
// -----------------------------------------------------------------------------

TEST_CASE("the selection: order, empty, and made for another file",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  make_adcirc_nc(dir / "a.nc", zeta_spec());
  SECTION("the table follows the order of the selection") {
    const auto read = read_ok(
        dir / "a.nc", request(AdcircKind::elevation, select({2, 0}, 3)));
    REQUIRE(read.value.size() == 2);
    CHECK(read.value.station(StationIndex{0}).id.view() == "2");
    CHECK(read.value.station(StationIndex{1}).id.view() == "0");
    CHECK(samples_of(read.value, 0, 0)[1] == sample(20.25));
    CHECK(samples_of(read.value, 1, 0)[1] == sample(0.25));
  }
  SECTION("an empty selection reads no station") {
    const auto read =
        read_ok(dir / "a.nc", request(AdcircKind::elevation, select({}, 3)));
    CHECK(read.value.size() == 0);
    CHECK(read.value.schema().size() == 1);
  }
  SECTION("a selection for another station count") {
    const auto read = mov::io::read_adcirc_netcdf(
        dir / "a.nc", request(AdcircKind::elevation, everything(4)), {});
    CHECK(format_error_of(read).code == FormatErrc::station_count_mismatch);
  }
}

// ---- reading in blocks
// -------------------------------------------------------------------------

TEST_CASE("blocks of any size, and any grouping, give the same table",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = velocity_spec();
  spec.stations = 9;
  spec.steps = 40;
  spec.value = [](std::size_t t, std::size_t s, std::size_t c) {
    if ((t * 7 + s * 3) % 11 == 0) {
      return -99999.0;  // fill here and there, in either component
    }
    return plain(t, s, c);
  };
  make_adcirc_nc(dir / "a.nc", spec);
  const auto req = request(AdcircKind::velocity, select({7, 0, 3, 4, 8, 1}, 9));

  const auto whole = read_ok(dir / "a.nc", req).value;
  for (const std::size_t slab : {1U, 7U, 9U, 100U, 360U}) {
    ReadContext ctx;
    ctx.limits.slab_elements = slab;
    CHECK(read_ok(dir / "a.nc", req, ctx).value == whole);
  }
  for (const std::size_t stride : {0U, 1U, 2U, 3U, 100U}) {
    for (const std::optional<std::size_t> chunk :
         {std::optional<std::size_t>{}, std::optional<std::size_t>{2},
          std::optional<std::size_t>{4}}) {
      const auto grouped = mov::io::detail::read_adcirc_netcdf(
          dir / "a.nc", req, {},
          mov::io::detail::GroupingPolicy{.stride = stride, .chunk = chunk});
      REQUIRE(grouped.has_value());
      CHECK(grouped->value == whole);
    }
  }
}

TEST_CASE("a time block read agrees with a read of each column",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.stations = 6;
  spec.steps = 25;
  spec.chunks = {5, 2};
  spec.fill = std::nullopt;  // no masking: the raw values are the samples
  spec.value = [](std::size_t t, std::size_t s, std::size_t) {
    return static_cast<double>(t * 100 + s);
  };
  make_adcirc_nc(dir / "a.nc", spec);
  ReadContext ctx;
  ctx.limits.slab_elements = 11;
  const auto read = read_ok(
      dir / "a.nc", request(AdcircKind::elevation, select({5, 2, 3}, 6)), ctx);

  // v4's way: one strided column at a time (a handle of its own, closed first).
  std::vector<std::vector<double>> columns;
  {
    auto file = mov::io::nc::File::open(dir / "a.nc", {});
    REQUIRE(file.has_value());
    for (const std::size_t s : {5U, 2U, 3U}) {
      auto column = file->read<double>(
          "zeta", {{.start = 0, .count = 25}, {.start = s, .count = 1}});
      REQUIRE(column.has_value());
      columns.push_back(*std::move(column));
    }
  }
  for (std::size_t p = 0; p < 3; ++p) {
    const auto got = samples_of(read.value, p, 0);
    REQUIRE(got.size() == 25);
    for (std::size_t t = 0; t < 25; ++t) {
      CHECK(got[t] == sample(columns[p][t]));
    }
  }
}

TEST_CASE("cancellation between blocks, and limits before the read",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.steps = 100;
  make_adcirc_nc(dir / "a.nc", spec);
  const auto req = request(AdcircKind::elevation, everything(3));

  SECTION("stopped from the start") {
    ReadContext ctx;
    ctx.stop = StopToken{[] { return true; }};
    const auto read = mov::io::read_adcirc_netcdf(dir / "a.nc", req, ctx);
    REQUIRE(not(read.has_value()));
    CHECK(std::holds_alternative<Cancelled>(read.error()));
  }
  SECTION("stopped after some blocks") {
    int polls = 0;
    ReadContext ctx;
    ctx.limits.slab_elements = 7;
    ctx.stop = StopToken{[&polls] { return ++polls > 20; }};
    const auto read = mov::io::read_adcirc_netcdf(dir / "a.nc", req, ctx);
    REQUIRE(not(read.has_value()));
    CHECK(std::holds_alternative<Cancelled>(read.error()));
    CHECK(polls > 20);
  }
  SECTION("more samples than max_elements") {
    ReadContext ctx;
    ctx.limits.max_elements = 299;  // 3 stations x 100 steps
    const auto read = mov::io::read_adcirc_netcdf(dir / "a.nc", req, ctx);
    REQUIRE(not(read.has_value()));
    const auto* error = nc_error_in(read.error());
    REQUIRE(error != nullptr);
    CHECK(error->status == mov::io::NcStatus{mov::io::WrapperFault::too_large});
    // One station fits.
    CHECK(mov::io::read_adcirc_netcdf(
              dir / "a.nc", request(AdcircKind::elevation, select({1}, 3)), ctx)
              .has_value());
  }
  SECTION("more stations than max_elements are not listed") {
    ReadContext ctx;
    ctx.limits.max_elements = 2;
    const auto inspected = mov::io::inspect_adcirc_netcdf(
        dir / "a.nc", {.crs = Epsg::wgs84()}, ctx);
    REQUIRE(not(inspected.has_value()));
    const auto* error = nc_error_in(inspected.error());
    REQUIRE(error != nullptr);
    CHECK(error->status == mov::io::NcStatus{mov::io::WrapperFault::too_large});
    CHECK(error->object == "station");
  }
  SECTION("a span wider than max_elements is read in windows of time") {
    // Stations 0 and 2 span three stations: 300 elements, over the limit; they
    // are 200 samples and what is held at once is one block.
    ReadContext ctx;
    ctx.limits.max_elements = 250;
    ctx.limits.slab_elements = 7;
    const auto windowed = mov::io::read_adcirc_netcdf(
        dir / "a.nc", request(AdcircKind::elevation, select({0, 2}, 3)), ctx);
    REQUIRE(windowed.has_value());
    const auto whole = read_ok(
        dir / "a.nc", request(AdcircKind::elevation, select({0, 2}, 3)));
    CHECK(windowed->value == whole.value);
  }
  SECTION("more bytes than max_result_bytes") {
    ReadContext ctx;
    ctx.limits.max_result_bytes = 300 * 16 - 1;
    const auto read = mov::io::read_adcirc_netcdf(dir / "a.nc", req, ctx);
    REQUIRE(not(read.has_value()));
    const auto* error = nc_error_in(read.error());
    REQUIRE(error != nullptr);
    CHECK(error->status == mov::io::NcStatus{mov::io::WrapperFault::too_large});
  }
}

// ---- positions
// -----------------------------------------------------------------------------------

TEST_CASE("positions in another CRS are projected, the native point is kept",
          "[io][adcirc][netcdf][projection]") {
  mov::test::configure_projection_database();
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.x = {500000.0, 600000.0, 400000.0};
  spec.y = {3000000.0, 3100000.0, 2900000.0};
  make_adcirc_nc(dir / "a.nc", spec);
  const auto crs = mov::test::epsg(26915);  // NAD83 / UTM zone 15N
  const auto read =
      read_ok(dir / "a.nc",
              request(AdcircKind::elevation, everything(3), cold_start(), crs));
  const auto& station = read.value.station(StationIndex{0});
  CHECK(station.location.lon() == Catch::Approx(-93.0).margin(1e-4));
  CHECK(station.location.lat() > 27.0);
  CHECK(station.location.lat() < 27.2);
  const auto native = station.native;
  REQUIRE(native.has_value());
  if (native) {
    CHECK(native->x() == 500000.0);
    CHECK(native->y() == 3000000.0);
    CHECK(native->crs() == crs);
  }
  // NAD83 to WGS 84 without grids is a datum shift of a few metres, which
  // PROJ says; the count is the number of points converted.
  CHECK(warning_count(read.warnings, WarningCode::crs_approximate) == 3);
}

TEST_CASE("positions that cannot be converted are errors with the station",
          "[io][adcirc][netcdf][projection]") {
  mov::test::configure_projection_database();
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.y = {29.0, 95.0, 27.0};  // station 1 is north of the pole
  spec.x = {-90.0, -91.0, -92.0};
  make_adcirc_nc(dir / "a.nc", spec);
  const auto read = mov::io::read_adcirc_netcdf(
      dir / "a.nc", request(AdcircKind::elevation, everything(3)), {});
  CHECK(format_error_of(read).code == FormatErrc::bad_coordinates);
  CHECK(format_error_of(read).station == 1U);

  // A point PROJ cannot transform is as bad.
  spec.x = {500000.0, 1e15, 500000.0};
  spec.y = {3000000.0, 3000000.0, 3000000.0};
  make_adcirc_nc(dir / "c.nc", spec);
  const auto far =
      mov::io::read_adcirc_netcdf(dir / "c.nc",
                                  request(AdcircKind::elevation, everything(3),
                                          cold_start(), mov::test::epsg(32615)),
                                  {});
  CHECK(format_error_of(far).code == FormatErrc::bad_coordinates);
  CHECK(format_error_of(far).station == 1U);

  make_adcirc_nc(dir / "b.nc", zeta_spec());
  const auto unknown = mov::io::read_adcirc_netcdf(
      dir / "b.nc",
      request(AdcircKind::elevation, everything(3), cold_start(),
              mov::test::epsg(999999)),
      {});
  CHECK(format_error_of(unknown).code == FormatErrc::unsupported_crs);
}

// ---- inspect
// ----------------------------------------------------------------------------------------

TEST_CASE("inspect: kind, variables, stations, time units",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = velocity_spec();
  spec.station_names = {"One", "Two", "Three"};
  spec.time_units = "seconds since 2012-06-01 00:00:00";
  make_adcirc_nc(dir / "a.nc", spec);
  const auto inspected =
      mov::io::inspect_adcirc_netcdf(dir / "a.nc", {.crs = Epsg::wgs84()}, {});
  REQUIRE(inspected.has_value());
  const auto& catalog = inspected->value;
  CHECK(catalog.kind == AdcircKind::velocity);
  CHECK(mov::io::adcirc_variables(catalog.kind) ==
        std::vector<std::string>{"u-vel", "v-vel"});
  CHECK(catalog.times == 5);
  REQUIRE(catalog.stations.size() == 3);
  CHECK(catalog.stations[2].name.view() == "Three");
  CHECK(catalog.stations[2].id.view() == "2");
  REQUIRE(catalog.time_units.has_value());
  if (catalog.time_units) {
    CHECK(catalog.time_units->text == "seconds since 2012-06-01 00:00:00");
    REQUIRE(catalog.time_units->parsed.has_value());
    if (catalog.time_units->parsed) {
      CHECK(catalog.time_units->parsed->unit == mov::io::CfTimeUnit::second);
    }
  }

  // A placeholder is reported as text and not parsed.
  spec.time_units = "seconds since Met";
  make_adcirc_nc(dir / "b.nc", spec);
  const auto placeholder =
      mov::io::inspect_adcirc_netcdf(dir / "b.nc", {.crs = Epsg::wgs84()}, {});
  REQUIRE(placeholder.has_value());
  CHECK(placeholder->value.time_units ==
        std::optional<mov::io::TimeUnitsAttr>{
            {.text = "seconds since Met", .parsed = std::nullopt}});
}

TEST_CASE("the readers close their file: it can be opened again at once",
          "[io][adcirc][netcdf]") {
  // One handle per file: in a debug build a reader that leaked its handle
  // would make the next open assert.
  const mov::test::ScratchDir dir;
  make_adcirc_nc(dir / "a.nc", zeta_spec());
  const auto path = dir / "a.nc";
  for (int round = 0; round < 3; ++round) {
    CHECK(mov::io::inspect_adcirc_netcdf(path, {.crs = Epsg::wgs84()}, {})
              .has_value());
    CHECK(mov::io::read_adcirc_netcdf(
              path, request(AdcircKind::elevation, everything(3)), {})
              .has_value());
    CHECK(mov::io::read_adcirc_netcdf(
              path, request(AdcircKind::pressure, everything(3)), {})
              .has_value() == false);  // fails, and closes all the same
    CHECK(mov::io::nc::File::open(path, {}).has_value());
  }
}

// ---- the legacy fixtures
// ----------------------------------------------------------
//
// MetOceanViewer/function_tests/ReadADCIRC/netCDF/fort.6x.nc are 4 MB files
// for three stations (the data is a few kB; the rest is HDF5 chunking and
// attributes). They are read in place and the tests skip when the legacy tree
// is not there. The same run's ASCII output is
// tests/fixtures/io/adcirc/legacy/fort.6x.

namespace {

struct LegacyOutput {
  const char* file;
  AdcircKind kind;
  std::size_t times;
};

constexpr std::array<LegacyOutput, 4> legacy_outputs{{
    {.file = "fort.61", .kind = AdcircKind::elevation, .times = 144},
    {.file = "fort.62", .kind = AdcircKind::velocity, .times = 48},
    {.file = "fort.71", .kind = AdcircKind::pressure, .times = 48},
    {.file = "fort.72", .kind = AdcircKind::wind, .times = 48},
}};

std::filesystem::path legacy_nc(const LegacyOutput& output) {
  const auto path = mov::test::legacy_file(std::string{"ReadADCIRC/netCDF/"} +
                                           output.file + ".nc");
  if (not path) {
    SKIP("the legacy tree (MetOceanViewer/function_tests) is not here");
  }
  return *path;
}

}  // namespace

TEST_CASE("legacy netCDF: the catalog of each output",
          "[io][adcirc][netcdf][legacy]") {
  for (const LegacyOutput& output : legacy_outputs) {
    CAPTURE(output.file);
    const auto path = legacy_nc(output);
    const auto inspected =
        mov::io::inspect_adcirc_netcdf(path, {.crs = Epsg::wgs84()}, {});
    REQUIRE(inspected.has_value());
    const auto& catalog = inspected->value;
    CHECK(catalog.kind == output.kind);
    CHECK(catalog.times == output.times);
    // station_name is there ("Station One"...), where v4 numbered the stations.
    REQUIRE(catalog.stations.size() == 3);
    CHECK(catalog.stations[0].name.view() == "Station One");
    CHECK(catalog.stations[1].name.view() == "Station Two");
    CHECK(catalog.stations[2].name.view() == "Station Three");
    // x and y are floats in these files: the double is the float's value.
    CHECK(catalog.stations[0].location.lon() == static_cast<double>(-90.0127F));
    CHECK(catalog.stations[0].location.lat() ==
          static_cast<double>(29.987793F));
    CHECK(catalog.stations[1].location.lon() == -90.5);
    CHECK(catalog.stations[2].location.lat() == 25.0);
    // The units attribute is the NCDATE placeholder of these runs.
    CHECK(catalog.time_units ==
          std::optional<mov::io::TimeUnitsAttr>{
              {.text = "seconds since Met", .parsed = std::nullopt}});
  }
}

TEST_CASE("legacy netCDF: a cold start is needed",
          "[io][adcirc][netcdf][legacy]") {
  const auto path = legacy_nc(legacy_outputs[0]);
  const auto result = mov::io::read_adcirc_netcdf(
      path, request(AdcircKind::elevation, everything(3), std::nullopt), {});
  CHECK(format_error_of(result).code == FormatErrc::cold_start_required);
}

TEST_CASE("legacy netCDF: first and last values are pinned",
          "[io][adcirc][netcdf][legacy]") {
  const auto read = [](const LegacyOutput& output) {
    return read_ok(legacy_nc(output), request(output.kind, everything(3)));
  };
  SECTION("fort.61: the first station is dry throughout") {
    const auto r = read(legacy_outputs[0]);
    CHECK(samples_of(r.value, 0, 0) == std::vector<Sample>(144, Sample{Dry{}}));
    const auto st1 = samples_of(r.value, 1, 0);
    CHECK(st1.front() == sample(0.91211551722566142));
    CHECK(st1.back() == sample(1.2906693860101193));
    CHECK(r.value.times(StationIndex{0}).front() == at_seconds(600.0));
    CHECK(r.value.times(StationIndex{0}).back() == at_seconds(86400.0));
    CHECK(r.warnings.empty());
  }
  SECTION("fort.62: u and v, and the magnitude (same as the ASCII reader)") {
    const auto r = read(legacy_outputs[1]);
    CHECK(samples_of(r.value, 0, 0).front() == sample(0.049298094832642407));
    CHECK(samples_of(r.value, 0, 0).back() == sample(0.06176053710657186));
    CHECK(samples_of(r.value, 0, 1).front() == sample(0.012227184138624888));
    CHECK(samples_of(r.value, 0, 1).back() == sample(-0.024420385957614345));
    const auto vector = mov::core::vector_series(
        r.value, StationIndex{0}, ColumnIndex{0}, ColumnIndex{1});
    REQUIRE(vector.has_value());
    const auto speed = vector->magnitude();
    CHECK(number(speed.samples().front()) ==
          Catch::Approx(0.0507918).epsilon(1e-6));
  }
  SECTION("fort.71: pressure") {
    const auto r = read(legacy_outputs[2]);
    CHECK(samples_of(r.value, 0, 0).front() == sample(10.322769043306057));
    CHECK(samples_of(r.value, 0, 0).back() == sample(10.316598498432811));
  }
  SECTION("fort.72: wind") {
    const auto r = read(legacy_outputs[3]);
    CHECK(samples_of(r.value, 0, 0).front() == sample(-8.4382305551879391));
    CHECK(samples_of(r.value, 0, 0).back() == sample(-8.9259051831365728));
    CHECK(samples_of(r.value, 0, 1).front() == sample(-2.1457132325492489));
    CHECK(samples_of(r.value, 0, 1).back() == sample(-3.1629436371490445));
  }
}

TEST_CASE("legacy: the ASCII and the netCDF output of one run agree to 1e-9",
          "[io][adcirc][netcdf][legacy]") {
  for (const LegacyOutput& output : legacy_outputs) {
    CAPTURE(output.file);
    const auto nc =
        read_ok(legacy_nc(output), request(output.kind, everything(3)));
    const auto ascii = mov::io::read_adcirc_ascii(
        mov::test::fixture(std::string{"io/adcirc/legacy/"} + output.file),
        mov::test::fixture("io/adcirc/legacy/stations.csv"), Epsg::wgs84(),
        {.kind = output.kind,
         .cold_start = cold_start(),
         .stations = everything(3)},
        {});
    REQUIRE(ascii.has_value());
    const StationTable& a = ascii->value;
    const StationTable& n = nc.value;
    // The same columns on the same axis; only the names differ.
    REQUIRE(a.schema().size() == n.schema().size());
    for (std::size_t k = 0; k < a.schema().size(); ++k) {
      CHECK(a.schema()[k] == n.schema()[k]);
    }
    for (std::size_t s = 0; s < 3; ++s) {
      const StationIndex station{s};
      const auto a_times = a.times(station);
      const auto n_times = n.times(station);
      REQUIRE(std::vector(a_times.begin(), a_times.end()) ==
              std::vector(n_times.begin(), n_times.end()));
      for (std::size_t k = 0; k < a.schema().size(); ++k) {
        const auto from_ascii = samples_of(a, s, k);
        const auto from_nc = samples_of(n, s, k);
        REQUIRE(from_ascii.size() == from_nc.size());
        for (std::size_t t = 0; t < from_nc.size(); ++t) {
          const auto x = from_ascii[t].value();
          const auto y = from_nc[t].value();
          REQUIRE(x.has_value() == y.has_value());
          if (x and y) {
            CHECK(std::abs(*x - *y) <= 1e-9 * std::max(1.0, std::abs(*y)));
          } else {
            CHECK(from_ascii[t] == from_nc[t]);  // both Dry or both Missing
          }
        }
      }
    }
  }
}

// ---- the grid's CRS decides what the vector components are ---------------

namespace {

// Station positions that are valid in EPSG:26915 (and nowhere as degrees).
AdcircNc projected_spec(AdcircNc spec) {
  spec.x = {500000.0, 510000.0, 520000.0};
  spec.y = {3000000.0, 3010000.0, 3020000.0};
  return spec;
}

}  // namespace

TEST_CASE("a geographic CRS keeps the registry's eastward and northward",
          "[io][adcirc][netcdf][regression][D28]") {
  mov::test::configure_projection_database();
  const mov::test::ScratchDir dir;
  make_adcirc_nc(dir / "a.nc", velocity_spec());
  // EPSG:4269 (NAD83) is geographic though it is not EPSG:4326.
  for (const int code : {4326, 4269}) {
    const auto read =
        read_ok(dir / "a.nc", request(AdcircKind::velocity, everything(3),
                                      cold_start(), mov::test::epsg(code)));
    CHECK(mov::core::token(read.value.schema()[0].quantity()) == "current_u");
    CHECK(mov::core::token(read.value.schema()[1].quantity()) == "current_v");
  }
}

TEST_CASE("a projected CRS makes the components grid-relative",
          "[io][adcirc][netcdf][regression][D28]") {
  mov::test::configure_projection_database();
  const mov::test::ScratchDir dir;
  const auto crs = mov::test::epsg(26915);
  SECTION("velocity: generic CF grid names, paired by assume_components") {
    AdcircNc spec = projected_spec(velocity_spec());
    spec.value = [](std::size_t, std::size_t, std::size_t c) {
      return c == 0 ? 3.0 : 4.0;
    };
    make_adcirc_nc(dir / "a.nc", spec);
    const auto read = read_ok(
        dir / "a.nc",
        request(AdcircKind::velocity, everything(3), cold_start(), crs));
    const auto& schema = read.value.schema();
    REQUIRE(schema.size() == 2);
    CHECK(mov::core::token(schema[0].quantity()) == "sea_water_x_velocity");
    CHECK(mov::core::token(schema[1].quantity()) == "sea_water_y_velocity");
    CHECK(schema[0].label() == "grid-relative current x");
    // The registry's pair would refuse them; the declared pair works.
    CHECK(not(mov::core::vector_series(read.value, StationIndex{0},
                                       ColumnIndex{0}, ColumnIndex{1})
                  .has_value()));
    const auto vector = mov::core::VectorSeries::assume_components(
        read.value.series(StationIndex{0}, ColumnIndex{0}),
        read.value.series(StationIndex{0}, ColumnIndex{1}));
    REQUIRE(vector.has_value());
    if (vector) {
      const auto speed = vector->magnitude();
      CHECK(number(speed.samples()[0]) == 5.0);
    }
  }
  SECTION("wind: x_wind and y_wind") {
    AdcircNc spec = projected_spec(AdcircNc{});
    spec.variables = {"windx", "windy"};
    make_adcirc_nc(dir / "a.nc", spec);
    const auto read =
        read_ok(dir / "a.nc",
                request(AdcircKind::wind, everything(3), cold_start(), crs));
    CHECK(mov::core::token(read.value.schema()[0].quantity()) == "x_wind");
    CHECK(mov::core::token(read.value.schema()[1].quantity()) == "y_wind");
  }
  SECTION("scalars are not vectors") {
    make_adcirc_nc(dir / "a.nc", projected_spec(zeta_spec()));
    const auto read = read_ok(
        dir / "a.nc",
        request(AdcircKind::elevation, everything(3), cold_start(), crs));
    CHECK(mov::core::token(read.value.schema()[0].quantity()) == "water_level");
  }
}

TEST_CASE("the ASCII reader takes the grid from the station file's CRS",
          "[io][adcirc][ascii][regression][D28]") {
  mov::test::configure_projection_database();
  const std::string stations_text =
      "3\n500000 3000000\n500010 3000000\n500020 3000000\n";
  const auto text = mov::test::fixture_text("io/adcirc/legacy/fort.62");
  for (const bool projected : {false, true}) {
    CAPTURE(projected);
    // The same three stations, as degrees or as UTM metres.
    const auto stations = mov::io::parse_adcirc_station_file(
        projected ? stations_text : "3\n-90 30\n-91 29\n-92 28\n",
        projected ? mov::test::epsg(26915) : Epsg::wgs84(), ReadContext{});
    REQUIRE(stations.has_value());
    const auto parsed =
        mov::io::parse_adcirc_ascii(text, stations->value,
                                    {.kind = AdcircKind::velocity,
                                     .cold_start = cold_start(),
                                     .stations = everything(3)},
                                    ReadContext{});
    REQUIRE(parsed.has_value());
    CHECK(mov::core::token(parsed->value.schema()[0].quantity()) ==
          (projected ? "sea_water_x_velocity" : "current_u"));
  }
}

TEST_CASE("the schema has one column per data variable",
          "[io][adcirc][netcdf]") {
  for (const AdcircKind kind :
       {AdcircKind::elevation, AdcircKind::velocity, AdcircKind::pressure,
        AdcircKind::wind, AdcircKind::ice,
        AdcircKind::water_level_correction}) {
    for (const mov::io::CrsKind grid :
         {mov::io::CrsKind::geographic, mov::io::CrsKind::projected}) {
      CHECK(mov::io::adcirc_variables(kind).size() ==
            mov::io::detail::adcirc_schema(kind, grid).size());
    }
  }
  // Only the vectors have a pair, and the pair is the first and second.
  CHECK(mov::io::adcirc_variables(AdcircKind::wind) ==
        std::vector<std::string>{"windx", "windy"});
}

TEST_CASE("speed and direction are of the vectors of ADCIRC's schema",
          "[io][adcirc][netcdf]") {
  using mov::io::CrsKind;
  using mov::io::detail::adcirc_schema;
  using mov::io::detail::AdcircWind;
  const auto derived = [](const std::vector<mov::core::SeriesMeta>& schema) {
    const auto table = mov::core::StationTable::make(
        mov::core::to_vector(
            schema | std::views::transform([](const auto& meta) {
              return mov::core::Variable{.meta = meta, .per_station = {}};
            })),
        {}, {});
    REQUIRE(table.has_value());
    return mov::core::to_vector(
        mov::core::derived_columns(*table) |
        std::views::transform([](const mov::core::DerivedColumn& column) {
          return std::string{mov::core::token(column.meta().quantity())};
        }));
  };
  using Tokens = std::vector<std::string>;
  CHECK(derived(adcirc_schema(AdcircKind::wind, CrsKind::geographic)) ==
        Tokens{"wind_speed", "wind_direction"});
  CHECK(derived(adcirc_schema(AdcircKind::wind, CrsKind::projected)) ==
        Tokens{"wind_speed"});
  CHECK(derived(adcirc_schema(AdcircKind::velocity, CrsKind::geographic)) ==
        Tokens{"current_speed"});
  CHECK(derived(adcirc_schema(AdcircKind::velocity, CrsKind::projected)) ==
        Tokens{"current_speed"});
  for (const CrsKind grid : {CrsKind::geographic, CrsKind::projected}) {
    CHECK(derived(adcirc_schema(AdcircKind::wind, grid,
                                {.wind = AdcircWind::stress}))
              .empty());
    CHECK(derived(adcirc_schema(AdcircKind::elevation, grid)).empty());
  }
}

TEST_CASE("the global ics is checked against the CRS", "[io][adcirc][netcdf]") {
  mov::test::configure_projection_database();
  const mov::test::ScratchDir dir;
  struct Case {
    std::optional<int> ics;
    bool projected;
    std::size_t warnings;
  };
  for (const Case c :
       {Case{
            .ics = 2, .projected = false, .warnings = 0},  // spherical, degrees
        Case{.ics = 1, .projected = true, .warnings = 0},  // Cartesian, UTM
        Case{.ics = 2, .projected = true, .warnings = 1},  // says degrees
        Case{.ics = 1, .projected = false, .warnings = 1},  // says metres
        Case{.ics = std::nullopt, .projected = true, .warnings = 0},
        Case{.ics = 3, .projected = true, .warnings = 0}}) {  // no ICS
    CAPTURE(c.ics.value_or(0), c.projected);
    AdcircNc spec = c.projected ? projected_spec(zeta_spec()) : zeta_spec();
    spec.ics = c.ics;
    make_adcirc_nc(dir / "a.nc", spec);
    const Epsg crs = c.projected ? mov::test::epsg(26915) : Epsg::wgs84();
    const auto read = read_ok(
        dir / "a.nc",
        request(AdcircKind::elevation, everything(3), cold_start(), crs));
    CHECK(warning_count(read.warnings, WarningCode::crs_mismatch) ==
          c.warnings);
    const auto inspected = mov::io::inspect_adcirc_netcdf(
        dir / "a.nc", {.crs = crs}, ReadContext{});
    REQUIRE(inspected.has_value());
    CHECK(warning_count(inspected->warnings, WarningCode::crs_mismatch) ==
          c.warnings);
  }
}

// ---- review fixes
// ---------------------------------------------------------------------

TEST_CASE("a 64-bit time is masked by its attributes like any other",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.time_type = TimeType::int64;
  spec.time_fill = -1;
  spec.times = {-1, 1200, 1800, 2400, 3000};  // the fill is the first time
  make_adcirc_nc(dir / "a.nc", spec);
  const auto read = mov::io::read_adcirc_netcdf(
      dir / "a.nc", request(AdcircKind::elevation, everything(3)), {});
  CHECK(format_error_of(read).code == FormatErrc::time_missing);
  CHECK(format_error_of(read).index == 0U);
}

TEST_CASE("a model attribute that is not text is not ADCIRC's",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.model_as_number = true;
  make_adcirc_nc(dir / "a.nc", spec);
  const auto inspected =
      mov::io::inspect_adcirc_netcdf(dir / "a.nc", {.crs = Epsg::wgs84()}, {});
  CHECK(format_error_of(inspected).code == FormatErrc::not_this_format);
}

TEST_CASE("legacy netCDF: the global ics is spherical, as EPSG:4326 is",
          "[io][adcirc][netcdf][legacy]") {
  const auto path = legacy_nc(legacy_outputs[0]);
  auto file = mov::io::nc::File::open(path, {});
  REQUIRE(file.has_value());
  if (file) {
    const auto ics =
        file->numeric_att<std::int32_t>(mov::io::nc::global, "ics");
    INFO((ics ? std::string{} : mov::test::what(mov::io::Error{ics.error()})));
    REQUIRE(ics.has_value());
    CHECK(ics.value_or(std::nullopt) ==
          std::optional<std::vector<std::int32_t>>{{2}});
  }
}

// ---- what ADCIRC writes (docs/model-formats.md) ----------------------------

TEST_CASE("cold start: a comment after NCDATE is not part of the date",
          "[io][adcirc][netcdf][regression]") {
  // ADCIRC copies the whole fort.15 line into `units`, the comment after the
  // date included, and cuts the text at 60 characters.
  const mov::test::ScratchDir dir;
  const Time epoch =
      mov::core::parse_utc_datetime("2020-04-28 00:00:00").value();
  for (const char* units :
       {"seconds since 2020-04-28 00:00:00 -00:00 ! NCDASE - BASE_DATE",
        "seconds since 2020-04-28 00:00:00 UTC   ! NCDATE - cold star",
        "seconds since 2020-04-28 00:00:00! NCDATE",
        "seconds since 2020-04-28 00:00 !"}) {
    CAPTURE(units);
    AdcircNc spec = zeta_spec();
    spec.time_units = units;
    make_adcirc_nc(dir / "a.nc", spec);
    const auto read =
        read_ok(dir / "a.nc",
                request(AdcircKind::elevation, everything(3), std::nullopt));
    CHECK(read.value.times(StationIndex{0})[0] ==
          epoch + std::chrono::seconds{600});
    // The warning shows the text as the file has it.
    const auto* used =
        mov::test::find_warning(read.warnings, WarningCode::epoch_used);
    REQUIRE(used != nullptr);
    CHECK(used->subject == units);

    const auto inspected = mov::io::inspect_adcirc_netcdf(
        dir / "a.nc", {.crs = Epsg::wgs84()}, ReadContext{});
    REQUIRE(inspected.has_value());
    const auto attribute = inspected->value.time_units.value_or(
        mov::io::TimeUnitsAttr{.text = "", .parsed = std::nullopt});
    CHECK(attribute.text == units);
    CHECK(attribute.parsed ==
          std::optional{mov::io::CfTimeUnits{
              .unit = mov::io::CfTimeUnit::second, .epoch = epoch}});
  }
}

TEST_CASE("cold start: base_date has the line that units cuts short",
          "[io][adcirc][netcdf][regression]") {
  // ADCIRC cuts `units` at 60 characters: here inside and before the zone.
  const mov::test::ScratchDir dir;
  const std::size_t blanks = GENERATE(24U, 27U);
  const std::string line =
      "2020-04-28 00:00:00" + std::string(blanks, ' ') + "+05:30";
  AdcircNc spec = zeta_spec();
  spec.time_units = ("seconds since " + line).substr(0, 60);
  spec.time_base_date = line;
  make_adcirc_nc(dir / "a.nc", spec);
  const auto read = read_ok(dir / "a.nc", request(AdcircKind::elevation,
                                                  everything(3), std::nullopt));
  const auto epoch = mov::core::parse_utc_datetime("2020-04-27T18:30:00Z");
  REQUIRE(epoch.has_value());
  CHECK(read.value.times(StationIndex{0})[0] ==
        *epoch + std::chrono::seconds{600});
  // The warning shows the text that was read.
  const auto* used =
      mov::test::find_warning(read.warnings, WarningCode::epoch_used);
  REQUIRE(used != nullptr);
  CHECK(used->subject == "seconds since " + line);
}

TEST_CASE("cold start: base_date when units is no date",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.time_units = GENERATE(std::optional<std::string>{},
                             std::optional{"seconds since Met"s});
  spec.time_base_date = "2020-04-28 00:00:00 ! NCDATE";
  make_adcirc_nc(dir / "a.nc", spec);
  const auto read = read_ok(dir / "a.nc", request(AdcircKind::elevation,
                                                  everything(3), std::nullopt));
  CHECK(read.value.times(StationIndex{0})[0] ==
        mov::core::parse_utc_datetime("2020-04-28T00:10:00Z").value());
}

TEST_CASE("cold start: units when base_date is no date or another",
          "[io][adcirc][netcdf][regression]") {
  // `units` is what every other program reads: a user who corrects the date
  // of a file with NCO or xarray corrects it there.
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.time_units = "seconds since 2020-04-28 00:00:00";
  // The third is a time zone removed by hand: `units` is the beginning of the
  // line, but nothing was cut.
  spec.time_base_date =
      GENERATE("Met"s, "1970-01-01 00:00:00"s, "2020-04-28 00:00:00 -06:00"s);
  make_adcirc_nc(dir / "a.nc", spec);
  const auto read = read_ok(dir / "a.nc", request(AdcircKind::elevation,
                                                  everything(3), std::nullopt));
  CHECK(read.value.times(StationIndex{0})[0] ==
        mov::core::parse_utc_datetime("2020-04-28T00:10:00Z").value());
}

TEST_CASE("cold start: units corrected in a file that had a long line",
          "[io][adcirc][netcdf][regression]") {
  // Shorter than the cut leaves it: the comment and the zone were taken out.
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.time_units = "seconds since 2020-04-28 00:00:00";
  spec.time_base_date = "2020-04-28 00:00:00 -06:00 ! NCDATE, the start of it";
  make_adcirc_nc(dir / "a.nc", spec);
  const auto read = read_ok(dir / "a.nc", request(AdcircKind::elevation,
                                                  everything(3), std::nullopt));
  CHECK(read.value.times(StationIndex{0})[0] ==
        mov::core::parse_utc_datetime("2020-04-28T00:10:00Z").value());
}

TEST_CASE("cold start: a line that is only a comment is no date",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.time_units = "seconds since ! NCDATE 2020-04-28 00:00:00";
  make_adcirc_nc(dir / "a.nc", spec);
  const auto read = mov::io::read_adcirc_netcdf(
      dir / "a.nc", request(AdcircKind::elevation, everything(3), std::nullopt),
      {});
  CHECK(format_error_of(read).code == FormatErrc::cold_start_required);
}

TEST_CASE("every ics but 1 is spherical", "[io][adcirc][netcdf][regression]") {
  // 20 to 24 are spherical with another map projection of the equations; a
  // rotated pole (a negative ICS) is written as its magnitude.
  mov::test::configure_projection_database();
  const mov::test::ScratchDir dir;
  for (const int ics : {2, 20, 21, 22, 23, 24}) {
    CAPTURE(ics);
    AdcircNc degrees = zeta_spec();
    degrees.ics = ics;
    make_adcirc_nc(dir / "degrees.nc", degrees);
    CHECK(warning_count(read_ok(dir / "degrees.nc",
                                request(AdcircKind::elevation, everything(3)))
                            .warnings,
                        WarningCode::crs_mismatch) == 0);
    AdcircNc metres = projected_spec(zeta_spec());
    metres.ics = ics;
    make_adcirc_nc(dir / "metres.nc", metres);
    CHECK(warning_count(read_ok(dir / "metres.nc",
                                request(AdcircKind::elevation, everything(3),
                                        cold_start(), mov::test::epsg(26915)))
                            .warnings,
                        WarningCode::crs_mismatch) == 1);
  }
}

TEST_CASE("a serial spherical run stores latitude in x and longitude in y",
          "[io][adcirc][netcdf][regression]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.ics = 2;
  spec.slam0 = -94.8;
  spec.sfea0 = 29.4;
  spec.x = {29.5, 29.25, 29.0};     // latitudes, in the variable `x`
  spec.y = {-95.0, -94.5, -94.25};  // longitudes, in the variable `y`
  make_adcirc_nc(dir / "fort.61.nc", spec);
  const auto read = read_ok(dir / "fort.61.nc",
                            request(AdcircKind::elevation, everything(3)));
  for (std::size_t s = 0; s < 3; ++s) {
    CHECK(read.value.station(StationIndex{s}).location.lat() == spec.x.at(s));
    CHECK(read.value.station(StationIndex{s}).location.lon() == spec.y.at(s));
  }
  const auto inspected = mov::io::inspect_adcirc_netcdf(
      dir / "fort.61.nc", {.crs = Epsg::wgs84()}, ReadContext{});
  REQUIRE(inspected.has_value());
  REQUIRE(inspected->value.stations.size() == 3);
  CHECK(inspected->value.stations[0].location.lat() == 29.5);
  const std::vector expected{
      Warning{.code = WarningCode::station_axes_exchanged, .count = 3}};
  CHECK(read.warnings == expected);
  CHECK(mov::test::find_warning(inspected->warnings,
                                WarningCode::station_axes_exchanged) !=
        nullptr);
}

// ---- which of x and y is the longitude ----

namespace {

// A spherical run and its stations as (longitude, latitude): three of them, a
// little apart, from the one given.
struct Run {
  std::optional<int> ics;
  std::optional<mov::core::Xy> centre;
  mov::core::Xy station;
};

enum class Written : std::uint8_t { right, exchanged };

AdcircNc run_spec(const Run& run, Written written) {
  AdcircNc spec = zeta_spec();
  spec.ics = run.ics;
  spec.slam0 = run.centre.transform([](mov::core::Xy p) { return p.x; });
  spec.sfea0 = run.centre.transform([](mov::core::Xy p) { return p.y; });
  spec.x = {run.station.x, run.station.x + 0.25, run.station.x + 0.5};
  spec.y = {run.station.y, run.station.y + 0.25, run.station.y + 0.5};
  if (written == Written::exchanged) {
    std::swap(spec.x, spec.y);
  }
  return spec;
}

// What a read made of a file: the first station, and which of the warnings
// about its axes it gave.
struct AxesRead {
  mov::core::Xy station;
  std::vector<WarningCode> warnings;
  friend bool operator==(const AxesRead&, const AxesRead&) = default;
};

bool is_about_axes(WarningCode code) {
  return code == WarningCode::station_axes_exchanged or
         code == WarningCode::station_axes_judged_exchanged or
         code == WarningCode::station_axes_uncertain;
}

AxesRead axes_read(const AdcircNc& spec,
                   AxisOrder axes = AxisOrder::automatic) {
  const mov::test::ScratchDir dir;
  make_adcirc_nc(dir / "a.nc", spec);
  AdcircNcRequest asked = request(AdcircKind::elevation, everything(3));
  asked.axes = axes;
  const auto read = read_ok(dir / "a.nc", asked);
  // An inspection says the same.
  const auto inspected = mov::io::inspect_adcirc_netcdf(
      dir / "a.nc", {.crs = Epsg::wgs84(), .axes = axes}, {});
  REQUIRE(inspected.has_value());
  const auto of = [](const std::vector<Warning>& warnings) {
    return mov::core::to_vector(warnings |
                                std::views::transform(&Warning::code) |
                                std::views::filter(is_about_axes));
  };
  const auto at = [](const auto& location) {
    return mov::core::Xy{.x = location.lon(), .y = location.lat()};
  };
  AxesRead out{.station = at(read.value.station(StationIndex{0}).location),
               .warnings = of(read.warnings)};
  CHECK(out == AxesRead{.station = at(inspected->value.stations[0].location),
                        .warnings = of(inspected->warnings)});
  return out;
}

mov::core::Xy turned(mov::core::Xy p) { return {.x = p.y, .y = p.x}; }

}  // namespace

TEST_CASE("the axes of a run whose stations lie at its centre are known",
          "[io][adcirc][netcdf][regression]") {
  const auto run = GENERATE(
      // New York, and the same with a centre and stations 20 degrees apart.
      Run{.ics = 2,
          .centre = mov::core::Xy{.x = -72.5, .y = 40.5},
          .station = {.x = -72.0, .y = 41.0}},
      Run{.ics = 2,
          .centre = mov::core::Xy{.x = -72.5, .y = 22.0},
          .station = {.x = -72.5, .y = 41.0}},
      // A centre in 0 to 360 degrees.
      Run{.ics = 2,
          .centre = mov::core::Xy{.x = 283.95, .y = 35.5},
          .station = {.x = -76.0, .y = 35.5}},
      // Another map projection of the equations: the stations must be nearer.
      Run{.ics = 22,
          .centre = mov::core::Xy{.x = -76.05, .y = 35.49},
          .station = {.x = -75.6, .y = 35.2}});
  CAPTURE(run.ics.value_or(0), run.station.x, run.station.y);
  CHECK(axes_read(run_spec(run, Written::right)) ==
        AxesRead{.station = run.station, .warnings = {}});
  CHECK(axes_read(run_spec(run, Written::exchanged)) ==
        AxesRead{.station = run.station,
                 .warnings = {WarningCode::station_axes_judged_exchanged}});
}

TEST_CASE("axes the file does not tell are read as written, with a warning",
          "[io][adcirc][netcdf][regression]") {
  // Neither way round is certain, so neither may pass in silence.
  const auto run = GENERATE(
      // The placeholder of a run that set no centre, and none at all.
      Run{.ics = 2,
          .centre = mov::core::Xy{.x = 0.0, .y = 0.0},
          .station = {.x = -72.0, .y = 41.0}},
      Run{.ics = 2, .centre = std::nullopt, .station = {.x = -72.0, .y = 41.0}},
      // The Levant of a mesh of the Mediterranean: near the centre both ways.
      Run{.ics = 2,
          .centre = mov::core::Xy{.x = 18.0, .y = 38.0},
          .station = {.x = 31.5, .y = 35.0}},
      // (0, 45) is the centre of a rotated pole (ICS -2 and -22, written as 2
      // and 22) and in rotated coordinates: Somalia is not in France.
      Run{.ics = 2,
          .centre = mov::core::Xy{.x = 0.0, .y = 45.0},
          .station = {.x = 48.0, .y = 5.0}},
      Run{.ics = 22,
          .centre = mov::core::Xy{.x = 0.0, .y = 45.0},
          .station = {.x = 46.0, .y = 1.0}},
      // Ten degrees off, with a projection whose centre need not be near.
      Run{.ics = 22,
          .centre = mov::core::Xy{.x = -66.0, .y = 35.0},
          .station = {.x = -76.0, .y = 35.0}});
  CAPTURE(run.ics.value_or(0), run.station.x, run.station.y);
  CHECK(axes_read(run_spec(run, Written::right)) ==
        AxesRead{.station = run.station,
                 .warnings = {WarningCode::station_axes_uncertain}});
  CHECK(axes_read(run_spec(run, Written::exchanged)) ==
        AxesRead{.station = turned(run.station),
                 .warnings = {WarningCode::station_axes_uncertain}});
}

TEST_CASE("a value that is no latitude decides the axes",
          "[io][adcirc][netcdf]") {
  // Whatever the centre: one station of the file is enough, and nothing south
  // of 86 degrees south is sea.
  const auto run = GENERATE(
      Run{.ics = 2, .centre = std::nullopt, .station = {.x = -95.0, .y = 29.0}},
      Run{.ics = 2, .centre = std::nullopt, .station = {.x = -86.5, .y = 29.0}},
      Run{.ics = 22,
          .centre = mov::core::Xy{.x = 0.0, .y = 45.0},
          .station = {.x = 89.75, .y = -60.0}});
  CAPTURE(run.station.x, run.station.y);
  CHECK(axes_read(run_spec(run, Written::right)) ==
        AxesRead{.station = run.station, .warnings = {}});
  CHECK(axes_read(run_spec(run, Written::exchanged)) ==
        AxesRead{.station = run.station,
                 .warnings = {WarningCode::station_axes_exchanged}});
}

TEST_CASE("a station without a position does not decide the axes",
          "[io][adcirc][netcdf][regression]") {
  // The fill and NaN are past every latitude, and no longitude.
  const mov::test::ScratchDir dir;
  const double nothing = GENERATE(default_fill, not_a_number, -99999.0);
  const auto written = GENERATE(Written::right, Written::exchanged);
  CAPTURE(nothing);
  AdcircNc spec = run_spec({.ics = 2,
                            .centre = mov::core::Xy{.x = -72.5, .y = 40.5},
                            .station = {.x = -72.0, .y = 41.0}},
                           written);
  (written == Written::right ? spec.y : spec.x)[1] = nothing;
  make_adcirc_nc(dir / "a.nc", spec);
  const auto read =
      read_ok(dir / "a.nc", request(AdcircKind::elevation, select({0, 2}, 3)));
  CHECK(read.value.station(StationIndex{0}).location.lon() == -72.0);
  CHECK(read.value.station(StationIndex{0}).location.lat() == 41.0);
  CHECK(warning_count(read.warnings, WarningCode::station_axes_exchanged) == 0);
  CHECK(warning_count(read.warnings, WarningCode::station_axes_uncertain) == 0);
}

TEST_CASE("the axes of a run that does not say its coordinates",
          "[io][adcirc][netcdf][regression]") {
  // No `ics`, or one ADCIRC does not have. The caller's CRS is geographic, so
  // the values count as for a spherical run; the centre, of a projection
  // nobody knows, does not.
  const auto ics = GENERATE(std::optional<int>{}, std::optional{7});
  const Run new_york{.ics = ics,
                     .centre = mov::core::Xy{.x = -72.5, .y = 40.5},
                     .station = {.x = -72.0, .y = 41.0}};
  CHECK(axes_read(run_spec(new_york, Written::right)) ==
        AxesRead{.station = new_york.station,
                 .warnings = {WarningCode::station_axes_uncertain}});
  CHECK(axes_read(run_spec(new_york, Written::exchanged)) ==
        AxesRead{.station = turned(new_york.station),
                 .warnings = {WarningCode::station_axes_uncertain}});
  const Run texas{
      .ics = ics, .centre = std::nullopt, .station = {.x = -95.0, .y = 29.0}};
  CHECK(axes_read(run_spec(texas, Written::right)) ==
        AxesRead{.station = texas.station, .warnings = {}});
  CHECK(axes_read(run_spec(texas, Written::exchanged)) ==
        AxesRead{.station = texas.station,
                 .warnings = {WarningCode::station_axes_exchanged}});
}

TEST_CASE("nothing is decided of a Cartesian run or of metres",
          "[io][adcirc][netcdf]") {
  mov::test::configure_projection_database();
  const AdcircNc spec =
      run_spec({.ics = 1,
                .centre = mov::core::Xy{.x = -72.5, .y = 40.5},
                .station = {.x = -72.0, .y = 41.0}},
               Written::exchanged);
  CHECK(axes_read(spec) ==
        AxesRead{.station = {.x = 41.0, .y = -72.0}, .warnings = {}});

  // A projected CRS: metres, whatever the run says, also when they are few
  // enough to pass for degrees (the corner of an idealized mesh).
  const mov::test::ScratchDir dir;
  AdcircNc metres = projected_spec(zeta_spec());
  metres.ics = GENERATE(std::optional<int>{}, std::optional{2});
  metres.x = GENERATE_COPY(metres.x, std::vector{10.0, 20.0, 30.0});
  make_adcirc_nc(dir / "a.nc", metres);
  const auto read =
      read_ok(dir / "a.nc", request(AdcircKind::elevation, everything(3),
                                    cold_start(), mov::test::epsg(26915)));
  CHECK(read.value.station(StationIndex{0}).native.transform([](const auto& p) {
    return p.x();
  }) == metres.x[0]);
  CHECK(std::ranges::none_of(read.warnings, is_about_axes, &Warning::code));
}

TEST_CASE("the caller's word on the axes is taken, without a warning",
          "[io][adcirc][netcdf][regression]") {
  const mov::core::Xy station{.x = -72.0, .y = 41.0};
  const auto centre =
      GENERATE(std::optional<mov::core::Xy>{},
               std::optional{mov::core::Xy{.x = -72.5, .y = 40.5}});
  const Run run{.ics = 2, .centre = centre, .station = station};
  CHECK(axes_read(run_spec(run, Written::exchanged), AxisOrder::exchanged) ==
        AxesRead{.station = station, .warnings = {}});
  CHECK(axes_read(run_spec(run, Written::right), AxisOrder::as_written) ==
        AxesRead{.station = station, .warnings = {}});
  // Also against what the file suggests.
  CHECK(axes_read(run_spec(run, Written::exchanged), AxisOrder::as_written) ==
        AxesRead{.station = turned(station), .warnings = {}});
  CHECK(axes_read(run_spec(run, Written::right), AxisOrder::exchanged) ==
        AxesRead{.station = turned(station), .warnings = {}});
}

TEST_CASE("the caller's word on the axes holds for a projected CRS too",
          "[io][adcirc][netcdf]") {
  mov::test::configure_projection_database();
  const mov::test::ScratchDir dir;
  AdcircNc metres = projected_spec(zeta_spec());
  const double easting = metres.x[0];
  std::swap(metres.x, metres.y);
  make_adcirc_nc(dir / "a.nc", metres);
  AdcircNcRequest asked = request(AdcircKind::elevation, everything(3),
                                  cold_start(), mov::test::epsg(26915));
  asked.axes = AxisOrder::exchanged;
  const auto read = read_ok(dir / "a.nc", asked);
  CHECK(read.value.station(StationIndex{0}).native.transform([](const auto& p) {
    return p.x();
  }) == easting);
}

// ---- units and the wind ----

TEST_CASE("a run in English units keeps feet",
          "[io][adcirc][netcdf][regression]") {
  // ADCIRC writes feet when its G is in ft/s2.
  using mov::core::LengthUnit;
  using mov::core::SpeedUnit;
  using mov::core::Unit;
  const mov::test::ScratchDir dir;
  AdcircNc zeta = zeta_spec();
  zeta.data_units = {"ft"};
  make_adcirc_nc(dir / "fort.61.nc", zeta);
  const auto elevation = read_ok(dir / "fort.61.nc",
                                 request(AdcircKind::elevation, everything(3)));
  CHECK(elevation.value.schema()[0].unit() ==
        std::optional<Unit>{LengthUnit::foot});
  CHECK(samples_of(elevation.value, 1, 0)[0] == sample(10.0));

  AdcircNc velocity = velocity_spec();
  velocity.data_units = {"ft s-1", "ft s-1"};
  make_adcirc_nc(dir / "fort.62.nc", velocity);
  const auto current =
      read_ok(dir / "fort.62.nc", request(AdcircKind::velocity, everything(3)));
  for (const auto& column : current.value.schema()) {
    CHECK(column.unit() == std::optional<Unit>{SpeedUnit::foot_per_second});
  }
}

TEST_CASE("wind speeds are in m s-1 also when their label says feet",
          "[io][adcirc][netcdf][regression]") {
  // The label follows G; the wind does not (NWS 4: knots times 0.5144).
  const mov::test::ScratchDir dir;
  const auto nws = GENERATE(std::optional<int>{}, std::optional{4},
                            std::optional{-12}, std::optional{305});
  AdcircNc spec;
  spec.variables = {"windx", "windy"};
  spec.nws = nws;
  spec.data_units = {"ft s-1", "ft s-1"};
  make_adcirc_nc(dir / "fort.72.nc", spec);
  const auto read =
      read_ok(dir / "fort.72.nc", request(AdcircKind::wind, everything(3)));
  for (const auto& column : read.value.schema()) {
    CHECK(column.unit() == std::optional<mov::core::Unit>{
                               mov::core::SpeedUnit::meter_per_second});
  }
  CHECK(read.warnings ==
        std::vector{Warning{.code = WarningCode::wind_unit_ignored,
                            .subject = "ft s-1"}});
}

TEST_CASE("a wind stress in feet keeps them", "[io][adcirc][netcdf]") {
  // It is what the forcing file holds, in the units of the run.
  const mov::test::ScratchDir dir;
  AdcircNc spec;
  spec.variables = {"windx", "windy"};
  spec.nws = 2;
  spec.data_units = {"ft s-2"};
  make_adcirc_nc(dir / "fort.72.nc", spec);
  const auto read =
      read_ok(dir / "fort.72.nc", request(AdcircKind::wind, everything(3)));
  CHECK(read.warnings.empty());
  CHECK(read.value.schema()[0].unit() == mov::core::parse_unit("ft2 s-2"));
}

TEST_CASE("the wind file of a stress-forced run is not a wind speed",
          "[io][adcirc][netcdf][regression]") {
  // NWS 1, 2 and 7 give ADCIRC a wind stress, and fort.72 holds that. For 1
  // and 2 the units of `windx` are m2 s-2 and `windy` has none; 7 is
  // labelled m s-1 all the same.
  const mov::test::ScratchDir dir;
  struct Case {
    std::optional<int> nws;
    std::vector<std::string> units;
    bool stress;
  };
  for (const Case& c : std::vector<Case>{
           {.nws = 2, .units = {"m2 s-2"}, .stress = true},
           {.nws = -2, .units = {"m2 s-2"}, .stress = true},
           {.nws = 7, .units = {"m s-1", "m s-1"}, .stress = true},
           {.nws = std::nullopt, .units = {"m2 s-2"}, .stress = true},
           // Waves: 100 times NRS is added to NWS, and 1000 times NCICE.
           {.nws = 302, .units = {"m2 s-2"}, .stress = true},
           {.nws = -312, .units = {"m2 s-2"}, .stress = false},
           {.nws = 12012, .units = {"m2 s-2"}, .stress = false},
           {.nws = 8, .units = {"m s-1", "m s-1"}, .stress = false},
           // What ADCIRC 51 wrote for a wind speed.
           {.nws = 12, .units = {"m s-2", "m s-2"}, .stress = false}}) {
    CAPTURE(c.nws.value_or(0), c.units);
    AdcircNc spec;
    spec.variables = {"windx", "windy"};
    spec.nws = c.nws;
    spec.data_units = c.units;
    make_adcirc_nc(dir / "fort.72.nc", spec);
    const auto read =
        read_ok(dir / "fort.72.nc", request(AdcircKind::wind, everything(3)));
    const auto& schema = read.value.schema();
    REQUIRE(schema.size() == 2);
    const auto speed =
        std::optional<mov::core::Unit>{mov::core::SpeedUnit::meter_per_second};
    CHECK((schema[0].unit() == speed) != c.stress);
    CHECK((schema[1].unit() == speed) != c.stress);
    CHECK(mov::core::token(schema[0].quantity()) ==
          (c.stress ? "wind_stress_x" : "wind_u"));
    CHECK(mov::core::token(schema[1].quantity()) ==
          (c.stress ? "wind_stress_y" : "wind_v"));
    if (c.stress) {
      CHECK(schema[1].unit() == mov::core::parse_unit("m2 s-2"));
    }
  }
}

TEST_CASE("a file with no time steps yet is an empty table",
          "[io][adcirc][netcdf]") {
  // adcprep creates the files before the run writes its first record.
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.steps = 0;
  make_adcirc_nc(dir / "fort.61.nc", spec);
  const auto read = read_ok(dir / "fort.61.nc",
                            request(AdcircKind::elevation, everything(3)));
  CHECK(read.value.size() == 3);
  CHECK(read.value.total_samples() == 0);
}

TEST_CASE("a unit ADCIRC does not write is said, and read as metric",
          "[io][adcirc][netcdf]") {
  const mov::test::ScratchDir dir;
  AdcircNc spec = zeta_spec();
  spec.data_units = {"fathoms"};
  make_adcirc_nc(dir / "a.nc", spec);
  const auto read =
      read_ok(dir / "a.nc", request(AdcircKind::elevation, everything(3)));
  CHECK(read.value.schema()[0].unit() ==
        std::optional<mov::core::Unit>{mov::core::LengthUnit::meter});
  const auto* odd =
      mov::test::find_warning(read.warnings, WarningCode::unrecognized_unit);
  REQUIRE(odd != nullptr);
  CHECK(odd->subject == "fathoms");
}

TEST_CASE("ice concentration and the water level correction",
          "[io][adcirc][netcdf][regression]") {
  const mov::test::ScratchDir dir;
  struct Case {
    AdcircKind kind;
    std::string variable;
    std::string units;
    std::string_view token;
    std::string_view unit;
  };
  for (const Case& c : {Case{.kind = AdcircKind::ice,
                             .variable = "iceaf",
                             .units = "unitless",
                             .token = "sea_ice_area_fraction",
                             .unit = "1"},
                        Case{.kind = AdcircKind::water_level_correction,
                             .variable = "dynamicWaterlevelCorrection",
                             .units = "ft",
                             .token = "water_level_correction",
                             .unit = "ft"}}) {
    CAPTURE(c.variable);
    AdcircNc spec;
    spec.variables = {c.variable};
    spec.data_units = {c.units};
    spec.fill = -99999.0;
    spec.value = [](std::size_t t, std::size_t s, std::size_t) {
      return t == 1 ? -99999.0 : static_cast<double>(s) / 4.0;
    };
    make_adcirc_nc(dir / "a.nc", spec);
    const auto inspected = mov::io::inspect_adcirc_netcdf(
        dir / "a.nc", {.crs = Epsg::wgs84()}, {});
    REQUIRE(inspected.has_value());
    CHECK(inspected->value.kind == c.kind);
    CHECK(mov::io::adcirc_variables(c.kind) == std::vector{c.variable});
    const auto read = read_ok(dir / "a.nc", request(c.kind, everything(3)));
    CHECK(read.warnings.empty());
    CHECK(mov::core::token(read.value.schema()[0].quantity()) == c.token);
    CHECK(read.value.schema()[0].unit() == mov::core::parse_unit(c.unit));
    const auto samples = samples_of(read.value, 2, 0);
    CHECK(samples[0] == sample(0.5));
    CHECK(samples[1] == Sample{});  // -99999 is no value; nothing is dry here
  }
}

// ---- the outline ----

TEST_CASE("the outline of a netCDF output needs no coordinate system",
          "[io][adcirc][netcdf][outline]") {
  using namespace std::chrono_literals;
  using mov::io::outline_adcirc_netcdf;
  const mov::test::ScratchDir dir;
  // Of a file that is as usual but for `change`.
  const auto outline = [&](auto change) {
    AdcircNc spec;
    change(spec);
    make_adcirc_nc(dir / "fort.nc", spec);
    auto found = outline_adcirc_netcdf(dir / "fort.nc", {});
    REQUIRE(found.has_value());
    return *std::move(found);
  };
  SECTION("degrees that only fit one way") {
    const auto found = outline([](AdcircNc& f) {
      f.x = {-90.5, -91.0, -91.5};
      f.y = {29.0, 28.0, 27.0};
    });
    CHECK(found.kind == mov::io::AdcircKind::elevation);
    CHECK(found.stations == 3);
    CHECK(found.steps ==
          mov::io::AdcircSteps{.count = 5, .first = 600s, .last = 3000s});
    CHECK(mov::test::must(found.time_units).parsed.has_value());
    CHECK(found.first == mov::core::Xy{.x = -90.5, .y = 29.0});
    CHECK_FALSE(found.either_order);
  }
  SECTION("degrees that fit both ways, and a grid that fits neither") {
    CHECK(outline([](AdcircNc& f) {
            f.x = {-76.0, -76.5, -77.0};
            f.y = {36.0, 36.1, 36.2};
          }).either_order);
    CHECK_FALSE(outline([](AdcircNc& f) {
                  f.x = {4.0e5, 4.1e5, 4.2e5};
                  f.y = {3.3e6, 3.3e6, 3.3e6};
                }).either_order);
  }
  SECTION("another unit of time, and none") {
    const auto hours = outline([](AdcircNc& f) {
      f.times = {1.0, 2.0, 3.0, 4.0, 5.0};
      f.time_units = "hours since 2010-01-01";
    });
    CHECK(hours.steps.last == std::chrono::milliseconds{5h});
    CHECK_FALSE(outline([](AdcircNc& f) { f.time_units.reset(); }).time_units);
  }
  SECTION("no records yet") {
    const auto empty = outline([](AdcircNc& f) { f.steps = 0; });
    CHECK(empty.steps == mov::io::AdcircSteps{.count = 0});
  }
  // The error of the outline of such a file, which the reader has too.
  const auto refused = [&](auto change) {
    AdcircNc spec;
    change(spec);
    make_adcirc_nc(dir / "fort.nc", spec);
    auto found = outline_adcirc_netcdf(dir / "fort.nc", {});
    REQUIRE_FALSE(found.has_value());
    return std::move(found).error();
  };
  SECTION("a calendar that is not read") {
    CHECK(std::get<mov::io::FormatError>(refused([](AdcircNc& f) {
            f.time_calendar = "360_day";
          })).code == FormatErrc::unsupported_calendar);
    CHECK(std::holds_alternative<mov::io::FormatError>(refused([](AdcircNc& f) {
      f.time_units.reset();
      f.time_calendar = "360_day";
    })));
  }
  SECTION("a unit of time without a date to count from") {
    const auto error =
        refused([](AdcircNc& f) { f.time_units = "hours since the start"; });
    CHECK(std::get<mov::io::ParseError>(error).code() ==
          mov::io::ParseErrc::bad_time_units);
    // ADCIRC's own are not refused, nor what names no unit.
    CHECK_FALSE(mov::test::must(outline([](AdcircNc& f) {
                                  f.time_units = "seconds since Met";
                                }).time_units)
                    .parsed);
    CHECK_FALSE(mov::test::must(outline([](AdcircNc& f) {
                                  f.time_units = "since the storm";
                                }).time_units)
                    .parsed);
  }
  SECTION("more samples than are read") {
    make_adcirc_nc(dir / "fort.nc", AdcircNc{});
    const auto large = outline_adcirc_netcdf(
        dir / "fort.nc", {.limits = {.max_result_bytes = 16}});
    REQUIRE_FALSE(large.has_value());
    const auto& error = std::get<mov::io::NcError>(large.error());
    CHECK(std::get<mov::io::WrapperFault>(error.status) ==
          mov::io::WrapperFault::too_large);
  }
  SECTION("what is no ADCIRC file") {
    AdcircNc other;
    other.model = "SCHISM";
    make_adcirc_nc(dir / "other.nc", other);
    CHECK_FALSE(outline_adcirc_netcdf(dir / "other.nc", {}));
  }
}
