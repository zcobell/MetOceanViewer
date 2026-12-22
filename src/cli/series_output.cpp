// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/series_output.hpp"

#include <chrono>
#include <cstddef>
#include <expected>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/total_size.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/error.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read.hpp"
#include "mov/io/series_json.hpp"
#include "mov/io/station_netcdf.hpp"

namespace mov::cli {

namespace {

using Daily = std::vector<io::DailyAtStation>;

Written no_warnings(std::expected<void, io::Error>&& r) {
  return std::move(r).transform([] { return std::vector<io::Warning>{}; });
}

/// IMEDS has no daily form (decision 34): its rows are instants.
io::Error no_daily_imeds() {
  return io::FormatError{.code = io::FormatErrc::unsupported_cadence,
                         .subject = "IMEDS"};
}

std::expected<io::Read<std::string>, io::Error> as_text(
    std::expected<std::string, io::FormatError>&& r) {
  return std::move(r)
      .transform([](std::string text) { return io::pure(std::move(text)); })
      .transform_error(io::lift<io::Error>);
}

std::expected<io::Read<std::string>, io::Error> format_text(
    const io::InstantSeries& data, TextFormat format) {
  switch (format) {
    case TextFormat::imeds:
      return io::format_imeds(data.table).transform_error(io::lift<io::Error>);
    case TextFormat::csv:
      return io::pure(io::format_csv(data.table));
    case TextFormat::json:
      return as_text(io::format_series_json(data.table, data.sublocations));
  }
  std::unreachable();  // the switch is total
}

std::expected<io::Read<std::string>, io::Error> format_text(
    std::span<const io::DailyAtStation> stations, TextFormat format) {
  switch (format) {
    case TextFormat::imeds:
      return std::unexpected{no_daily_imeds()};
    case TextFormat::csv:
      return io::pure(io::format_csv(stations));
    case TextFormat::json:
      return as_text(io::format_series_json(stations));
  }
  std::unreachable();  // the switch is total
}

Written write_file(const FileOutput& output, const io::InstantSeries& data,
                   std::chrono::sys_seconds now, const core::StopToken& stop) {
  switch (output.format) {
    case OutputFormat::netcdf:
      return io::write_station_netcdf(output.path, data.table, {}, now, stop);
    case OutputFormat::imeds:
      return io::write_imeds(output.path, data.table, "MetOceanViewer", stop);
    case OutputFormat::csv:
      return no_warnings(io::write_csv(output.path, data.table, stop));
    case OutputFormat::json:
      return no_warnings(io::write_series_json(output.path, data.table,
                                               data.sublocations, stop));
  }
  std::unreachable();  // the switch is total
}

Written write_file(const FileOutput& output,
                   std::span<const io::DailyAtStation> stations,
                   std::chrono::sys_seconds now, const core::StopToken& stop) {
  switch (output.format) {
    case OutputFormat::netcdf:
      return io::write_station_netcdf(output.path, stations, {}, now, stop);
    case OutputFormat::imeds:
      return std::unexpected{no_daily_imeds()};
    case OutputFormat::csv:
      return no_warnings(io::write_csv(output.path, stations, stop));
    case OutputFormat::json:
      return no_warnings(io::write_series_json(output.path, stations, stop));
  }
  std::unreachable();  // the switch is total
}

}  // namespace

Written write_series(const FileOutput& output, const SeriesData& data,
                     std::chrono::sys_seconds now,
                     const core::StopToken& stop) {
  return std::visit(
      [&](const auto& d) { return write_file(output, d, now, stop); }, data);
}

std::expected<io::Read<std::string>, io::Error> format_series(
    const SeriesData& data, TextFormat format, const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return std::unexpected{io::Error{io::Cancelled{}}};
  }
  auto text =
      std::visit([&](const auto& d) { return format_text(d, format); }, data);
  if (stop.stop_requested()) {
    return std::unexpected{io::Error{io::Cancelled{}}};
  }
  return text;
}

std::size_t daily_samples(std::span<const io::DailyAtStation> stations) {
  return core::total_size(stations |
                          std::views::transform(&io::DailyAtStation::data));
}

std::size_t samples_in(const SeriesData& data) {
  return std::visit(
      core::Overloaded{
          [](const io::InstantSeries& t) { return t.table.total_samples(); },
          [](const Daily& d) { return daily_samples(d); }},
      data);
}

}  // namespace mov::cli
