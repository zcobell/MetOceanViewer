// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The daily station netCDF file (docs/station-netcdf.md 16): daily values
// become the one-column table the writer writes (each day at its 00:00, the
// day's number times 86,400,000 ms), and a daily file's table becomes daily
// values again. The writer's daily checks come first, then the table
// writer's.

#include "station_netcdf_daily.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/detail/civil_time.hpp"
#include "mov/io/detail/table_error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/warning.hpp"

namespace mov::io {

namespace {

namespace sn = detail::station_nc;

std::unexpected<Error> refuse(FormatErrc code, std::string subject,
                              std::optional<std::size_t> station = {},
                              std::optional<std::size_t> index = {}) {
  return std::unexpected<Error>{FormatError{.code = code,
                                            .subject = std::move(subject),
                                            .station = station,
                                            .index = index}};
}

/// What of `s` differs from `first`, in the order of the documented
/// subjects, or nullopt.
std::optional<std::string_view> difference(const DailyAtStation& s,
                                           const DailyAtStation& first) {
  const core::SeriesMeta& a = s.data.meta();
  const core::SeriesMeta& b = first.data.meta();
  if (a == b and s.data.statistic() == first.data.statistic()) {
    return std::nullopt;  // the usual case: one comparison
  }
  if (a.quantity() != b.quantity()) {
    return "quantity";
  }
  if (a.label() != b.label()) {
    return "label";
  }
  if (a.unit() != b.unit()) {
    return "unit";
  }
  if (a.datum() != b.datum()) {
    return "datum";
  }
  if (s.data.statistic() != first.data.statistic()) {
    return "statistic";
  }
  return std::nullopt;
}

/// One data variable: every element as the first (inconsistent_metadata),
/// with a statistic CF has a method for and that means something for the
/// unit (unsupported_statistic: no method, or the sum of a temperature). The
/// method, resolved once here.
std::expected<CellMethod, Error> check_series(
    std::span<const DailyAtStation> stations) {
  if (stations.empty()) {
    return refuse(FormatErrc::empty_collection, "station");
  }
  for (std::size_t i = 1; i < stations.size(); ++i) {
    if (const auto what = difference(stations[i], stations.front())) {
      return refuse(FormatErrc::inconsistent_metadata, std::string{*what}, i);
    }
  }
  const core::usgs::StatisticId statistic = stations.front().data.statistic();
  const std::optional<CellMethod> method = daily_cell_method(statistic);
  const std::optional<core::Unit>& unit = stations.front().data.meta().unit();
  const bool temperature_sum =
      method == CellMethod::sum and unit and core::is_temperature(*unit);
  if (not method or temperature_sum) {
    return refuse(FormatErrc::unsupported_statistic,
                  std::string{statistic.view()});
  }
  return *method;
}

/// 00:00 of each day, as the instant the format stores (the day's number of
/// milliseconds; no time zone applies to a calendar day).
core::TimeAxis midnights(std::span<const std::chrono::local_days> days) {
  // A day past +-(2^53 - 1) ms is left to StationTable::make to refuse
  // (TimeOutOfRange at the first); the clamp keeps the product within int64.
  constexpr std::int64_t bound =
      (core::max_abs_time_ms / detail::ms_per_day) + 1;
  return core::to_vector(
      days | std::views::transform([bound](std::chrono::local_days d) {
        const std::int64_t n = d.time_since_epoch().count();
        const std::int64_t clamped = std::clamp(n, -bound, bound);
        return core::Time{
            std::chrono::milliseconds{clamped * detail::ms_per_day}};
      }));
}

/// The one-column table of the daily values and what the daily file adds.
struct DailyTable {
  core::StationTable table;
  sn::DailyColumn column;
};

std::expected<DailyTable, Error> daily_table(
    std::span<const DailyAtStation> stations, CellMethod method) {
  // Station p is on axis p.
  auto rows = core::to_vector(
      std::views::iota(std::size_t{0}, stations.size()) |
      std::views::transform([stations](std::size_t p) {
        return core::StationRow{.station = stations[p].station, .axis = p};
      }));
  auto axes = core::to_vector(
      stations | std::views::transform([](const DailyAtStation& s) {
        return midnights(s.data.days());
      }));
  auto columns = core::to_vector(
      stations | std::views::transform([](const DailyAtStation& s) {
        return core::Column(s.data.samples().begin(), s.data.samples().end());
      }));
  auto sublocations = core::to_vector(
      stations | std::views::transform(&DailyAtStation::sublocation));
  std::vector<core::Variable> variables;
  variables.push_back({.meta = stations.front().data.meta(),
                       .per_station = std::move(columns)});
  auto table = core::StationTable::make(std::move(variables), std::move(axes),
                                        std::move(rows));
  if (not table) {
    // The ids and the times can be refused: name the station.
    FormatError e = detail::to_format_error(table.error());
    if (e.station and *e.station < stations.size()) {
      e.subject = std::string{stations[*e.station].station.id.view()};
    }
    return std::unexpected<Error>{std::move(e)};
  }
  return DailyTable{.table = *std::move(table),
                    .column = {.statistic = stations.front().data.statistic(),
                               .method = method,
                               .sublocations = std::move(sublocations)}};
}

std::expected<DailyTable, Error> checked_table(
    std::span<const DailyAtStation> stations) {
  return check_series(stations).and_then(
      [&](CellMethod method) { return daily_table(stations, method); });
}

}  // namespace

namespace detail::station_nc {

std::expected<std::vector<DailyAtStation>, Error> daily_stations(
    const core::StationTable& table, core::usgs::StatisticId statistic,
    std::span<const std::optional<core::usgs::Sublocation>> sublocations,
    std::span<const std::size_t> file_station) {
  std::vector<DailyAtStation> out;
  out.reserve(table.size());
  for (const core::StationIndex i : table.stations()) {
    const std::span<const core::Time> times = table.times(i);
    const auto off_midnight = std::ranges::find_if(times, [](core::Time t) {
      return t.time_since_epoch().count() % ms_per_day != 0;
    });
    if (off_midnight != times.end()) {
      return refuse(FormatErrc::time_not_midnight, "time",
                    file_station[i.value()],
                    static_cast<std::size_t>(off_midnight - times.begin()));
    }
    // Exact: a multiple of a day, and within +-2^53 ms (|days| < 2^27).
    std::vector<std::chrono::local_days> days =
        core::to_vector(times | std::views::transform([](core::Time t) {
                          return std::chrono::local_days{
                              std::chrono::duration_cast<std::chrono::days>(
                                  t.time_since_epoch())};
                        }));
    const std::span<const core::Sample> samples =
        table.column(i, core::ColumnIndex{0});
    auto series = core::DailySeries::make(
        table.schema().front(), std::move(days),
        std::vector<core::Sample>(samples.begin(), samples.end()), statistic);
    if (not series) {
      // Unreachable: the table's times are strictly increasing and as many
      // as its samples, and so are the days. Kept total, with the index.
      const auto* order = std::get_if<core::TimeNotIncreasing>(&series.error());
      return refuse(
          FormatErrc::time_not_increasing, "time", file_station[i.value()],
          order != nullptr ? std::optional{order->index} : std::nullopt);
    }
    out.push_back({.station = table.station(i),
                   .data = *std::move(series),
                   .sublocation = sublocations[i.value()]});
  }
  return out;
}

}  // namespace detail::station_nc

std::expected<std::vector<Warning>, Error> validate_station_netcdf(
    std::span<const DailyAtStation> stations,
    const StationNcWriteOptions& options) {
  return checked_table(stations).and_then([&](const DailyTable& d) {
    return sn::validate_table(d.table, options, {}, d.column);
  });
}

std::expected<FileWritten, Error> write_station_netcdf(
    const std::filesystem::path& path, std::span<const DailyAtStation> stations,
    const StationNcWriteOptions& options, std::chrono::sys_seconds now,
    const StopToken& stop) {
  return checked_table(stations).and_then([&](const DailyTable& d) {
    return sn::write_table(path, d.table, options, now, d.column,
                           {.fault = {}, .stop = stop});
  });
}

}  // namespace mov::io
