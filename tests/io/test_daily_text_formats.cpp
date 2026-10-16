// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Daily values (decision 34) in the text formats: CSV writes a `date` column
// in place of `time_utc`, plus the statistic and the sublocation; IMEDS
// refuses them (`unsupported_cadence`).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/units.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/detail/civil_time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/export_format.hpp"
#include "mov/io/imeds.hpp"
#include "mov/test/scratch_dir.hpp"
#include "table_helpers.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace test = mov::test;
using core::usgs::StatisticId;
using std::chrono::local_days;

constexpr std::string_view header =
    "station_id,station_name,date,quantity,value,status,unit,datum,statistic,"
    "sublocation\r\n";

local_days ymd(int y, unsigned m, unsigned d) {
  return local_days{std::chrono::year{y} / std::chrono::month{m} /
                    std::chrono::day{d}};
}

io::DailyAtStation at(std::string id, std::string name, core::SeriesMeta meta,
                      std::vector<local_days> days,
                      std::vector<core::Sample> samples, StatisticId statistic,
                      std::optional<std::string> sublocation = {}) {
  auto series = core::DailySeries::make(std::move(meta), std::move(days),
                                        std::move(samples), statistic);
  REQUIRE(series.has_value());
  std::optional<core::usgs::Sublocation> sub;
  if (sublocation) {
    auto made = core::usgs::Sublocation::make(*sublocation);
    REQUIRE(made.has_value());
    sub = *std::move(made);
  }
  return {.station = test::file_station({.id = std::move(id),
                                         .name = std::move(name),
                                         .where = test::location(38.9, -77.1),
                                         .times = {},
                                         .samples = {}}),
          .data = *std::move(series),
          .sublocation = std::move(sub)};
}

core::SeriesMeta discharge() {
  return core::SeriesMeta::make(
      {.quantity = core::Quantity::discharge,
       .label = "Discharge",
       .unit = core::DischargeUnit::cubic_meter_per_second});
}

core::SeriesMeta gage_feet() {
  const auto with =
      core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                              .label = "Gage height",
                              .unit = core::LengthUnit::foot})
          .assume_datum(core::VerticalDatum::stnd);
  REQUIRE(with.has_value());
  return *with;
}

std::vector<io::DailyAtStation> two_sites() {
  return {at("USGS-01646500", "POTOMAC RIVER", discharge(),
             {ymd(2024, 1, 1), ymd(2024, 1, 2), ymd(2024, 1, 3)},
             {test::value(350.5), core::Missing{}, core::Dry{}},
             StatisticId::mean()),
          at("USGS-02431011", "=LOCK, A", gage_feet(), {ymd(1969, 12, 31)},
             {test::value(-2.5)}, StatisticId::maximum(), "Tailwater")};
}

}  // namespace

TEST_CASE("format_csv of daily values: a date column (golden)",
          "[io][csv][daily]") {
  CHECK(io::format_csv(two_sites()) ==
        std::string{header} +
            "USGS-01646500,POTOMAC RIVER,2024-01-01,discharge,350.500000,value,"
            "m3/s,,00003,\r\n"
            "USGS-01646500,POTOMAC RIVER,2024-01-02,discharge,,missing,m3/s,,"
            "00003,\r\n"
            "USGS-01646500,POTOMAC RIVER,2024-01-03,discharge,,dry,m3/s,,"
            "00003,\r\n"
            "USGS-02431011,\"'=LOCK, A\",1969-12-31,water_level,-2.500000,"
            "value,ft,STND,00001,Tailwater\r\n");
}

TEST_CASE("format_csv of daily values: no element, years outside 0000-9999",
          "[io][csv][daily]") {
  CHECK(io::format_csv(std::vector<io::DailyAtStation>{}) == header);
  const auto far = [](std::int64_t year) {
    // (days' rep may be 32 bits: the library's cast narrows)
    return local_days{std::chrono::duration_cast<std::chrono::days>(
        std::chrono::duration<std::int64_t, std::chrono::days::period>{
            io::detail::days_from_civil(year, 1, 2)})};
  };
  const std::vector<io::DailyAtStation> d{
      at("S", "s", discharge(), {far(-1), far(0), far(10000), far(123456)},
         {test::value(1), test::value(2), test::value(3), test::value(4)},
         StatisticId::minimum(), "+sensor;1")};
  const std::string csv = io::format_csv(d);
  CHECK(csv == std::string{header} +
                   "S,s,-0001-01-02,discharge,1.000000,value,m3/s,,00002,"
                   "\"'+sensor;1\"\r\n"
                   "S,s,0000-01-02,discharge,2.000000,value,m3/s,,00002,"
                   "\"'+sensor;1\"\r\n"
                   "S,s,10000-01-02,discharge,3.000000,value,m3/s,,00002,"
                   "\"'+sensor;1\"\r\n"
                   "S,s,123456-01-02,discharge,4.000000,value,m3/s,,00002,"
                   "\"'+sensor;1\"\r\n");
}

TEST_CASE("write_csv of daily values streams format_csv's text",
          "[io][csv][daily]") {
  const test::ScratchDir dir;
  // Enough rows for several 64 KiB chunks.
  std::vector<local_days> days;
  std::vector<core::Sample> samples;
  for (int n = 0; n < 5000; ++n) {
    days.push_back(ymd(2000, 1, 1) + std::chrono::days{n});
    samples.push_back(test::value(n * 0.5));
  }
  std::vector<io::DailyAtStation> d = two_sites();
  d.push_back(at("USGS-3", "Many days", discharge(), std::move(days),
                 std::move(samples), StatisticId::mean()));
  const auto path = dir / "daily.csv";
  REQUIRE(io::write_csv(path, d).has_value());
  const std::string text = test::read_bytes(path);
  CHECK(text == io::format_csv(d));
  CHECK(text.size() > (std::size_t{1} << 17));
}

namespace {

// Whether each writer takes daily values: IMEDS's overloads are deleted.
template <class Daily>
constexpr bool imeds_formats = requires(Daily d) {
  io::format_imeds(d);
} or requires(Daily d) { io::format_imeds(d, "source"); };
template <class Daily>
constexpr bool imeds_writes =
    requires(Daily d) { io::write_imeds(std::filesystem::path{}, d); };
template <class Daily>
constexpr bool csv_formats = requires(Daily d) { io::format_csv(d); };

}  // namespace

TEST_CASE("IMEDS does not take daily values (decision 34)",
          "[io][imeds][daily]") {
  using Span = std::span<const io::DailyAtStation>;
  using Vector = std::vector<io::DailyAtStation>;
  STATIC_REQUIRE(not imeds_formats<Span>);
  STATIC_REQUIRE(not imeds_formats<Vector>);
  STATIC_REQUIRE(not imeds_writes<Span>);
  STATIC_REQUIRE(not imeds_writes<Vector>);
  STATIC_REQUIRE(csv_formats<Span>);
  STATIC_REQUIRE(imeds_formats<core::StationTable>);
  // The run-time question, for the CLI and the UI.
  STATIC_REQUIRE(not io::accepts_daily(io::ExportFormat::imeds));
  STATIC_REQUIRE(io::accepts_daily(io::ExportFormat::station_netcdf));
  STATIC_REQUIRE(io::accepts_daily(io::ExportFormat::csv));
  STATIC_REQUIRE(io::accepts_daily(io::ExportFormat::series_json));
}
