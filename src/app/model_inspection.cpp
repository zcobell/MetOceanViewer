// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/model_inspection.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <expected>
#include <filesystem>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/error.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/warning.hpp"
#include "mov/view/run_form.hpp"

namespace mov::app {

namespace {

using view::CrsFault;
using view::PlaceAnswer;
using view::PlaceQuestion;
using Fault = std::variant<CrsFault, io::Error>;

/// Whether `at` could be a longitude and a latitude, in either order.
[[nodiscard]] bool could_be_degrees(core::Xy at) {
  const double x = std::abs(at.x);
  const double y = std::abs(at.y);
  return std::max(x, y) <= 360.0 and std::min(x, y) <= 90.0;
}

/// Why positions such as `first` are not in a system of `kind`, if their size
/// alone says so.
[[nodiscard]] std::optional<Fault> misfit(io::CrsKind kind, core::Xy first) {
  const bool degrees = could_be_degrees(first);
  if (kind == io::CrsKind::geographic) {
    return degrees ? std::nullopt : std::optional<Fault>{CrsFault::not_degrees};
  }
  return degrees ? std::optional<Fault>{CrsFault::not_a_grid} : std::nullopt;
}

[[nodiscard]] CrsFault fault_of(const io::ProjectionError& error) {
  return error.code == io::ProjectionErrc::database_unavailable
             ? CrsFault::no_database
             : CrsFault::unknown;
}

/// `error` of a reader that projects: of the coordinate system, or of the file.
[[nodiscard]] Fault fault_of(io::Error error) {
  if (const auto* const format = std::get_if<io::FormatError>(&error)) {
    switch (format->code) {
      case io::FormatErrc::unsupported_crs:
        return CrsFault::unknown;
      case io::FormatErrc::projection_unavailable:
        return CrsFault::no_database;
      case io::FormatErrc::bad_coordinates:
        return CrsFault::no_place;
      default:
        break;
    }
  }
  return error;
}

/// The same of the station file, whose reader says of a position outside the
/// ranges of a Location only that a number is.
[[nodiscard]] Fault station_file_fault(io::Error error) {
  const auto* const parse = std::get_if<io::ParseError>(&error);
  return parse != nullptr and parse->code() == io::ParseErrc::out_of_range
             ? Fault{CrsFault::no_place}
             : fault_of(std::move(error));
}

[[nodiscard]] bool is_cancelled(const io::Error& error) {
  return std::holds_alternative<io::Cancelled>(error);
}

[[nodiscard]] std::optional<core::Location> first_place(
    const std::vector<core::FileStation>& stations) {
  return stations.empty() ? std::nullopt
                          : std::optional{stations.front().location};
}

using Answer = std::expected<PlaceAnswer, io::Error>;

/// `answer` with `fault`, but for a stop, which is no answer.
[[nodiscard]] Answer with_fault(PlaceAnswer answer, Fault fault) {
  if (const auto* const error = std::get_if<io::Error>(&fault);
      error != nullptr and is_cancelled(*error)) {
    return std::unexpected{*error};
  }
  answer.fault = std::move(fault);
  return answer;
}

/// Adds what the station file `file` says to `answer`, whose system is of the
/// kind `crs`.
[[nodiscard]] Answer places_in_station_file(PlaceAnswer answer, io::CrsKind crs,
                                            const std::filesystem::path& file,
                                            const io::ReadContext& ctx) {
  const auto outline = io::read_adcirc_station_outline(file);
  if (not outline) {
    return with_fault(std::move(answer), Fault{outline.error()});
  }
  answer.stations = outline->stations;
  answer.first = outline->first;
  if (outline->first) {
    if (auto fault = misfit(crs, *outline->first)) {
      return with_fault(std::move(answer), *std::move(fault));
    }
  }
  auto stations = io::read_adcirc_station_file(file, answer.asked.crs, ctx);
  if (not stations) {
    return with_fault(std::move(answer),
                      station_file_fault(std::move(stations).error()));
  }
  answer.placed = first_place(stations->value);
  return answer;
}

[[nodiscard]] bool has(const std::vector<io::Warning>& warnings,
                       io::WarningCode code) {
  return std::ranges::contains(warnings, code, &io::Warning::code);
}

/// The same of the netCDF file at `path`, of which `answer` has the first
/// station.
[[nodiscard]] Answer places_in_netcdf(PlaceAnswer answer, io::CrsKind crs,
                                      const std::filesystem::path& path,
                                      const io::ReadContext& ctx) {
  if (answer.first) {
    if (auto fault = misfit(crs, *answer.first)) {
      return with_fault(std::move(answer), *std::move(fault));
    }
  }
  auto found = io::inspect_adcirc_netcdf(
      path, {.crs = answer.asked.crs, .axes = answer.asked.axes}, ctx);
  if (not found) {
    return with_fault(std::move(answer), fault_of(std::move(found).error()));
  }
  using enum io::WarningCode;
  answer.stations = found->value.stations.size();
  answer.placed = first_place(found->value.stations);
  answer.exchanged = answer.asked.axes == io::AxisOrder::exchanged or
                     has(found->warnings, station_axes_exchanged) or
                     has(found->warnings, station_axes_judged_exchanged);
  constexpr std::array doubtful{station_axes_judged_exchanged,
                                station_axes_uncertain, crs_mismatch};
  answer.doubts = core::to_vector(
      found->warnings | std::views::filter([&](const io::Warning& warning) {
        return std::ranges::contains(doubtful, warning.code);
      }));
  return answer;
}

/// find_places of a netCDF file whose first station, as written, is known.
[[nodiscard]] Answer netcdf_places(const std::filesystem::path& path,
                                   const PlaceQuestion& question,
                                   std::optional<core::Xy> first,
                                   const io::ReadContext& ctx) {
  auto crs = io::crs_info(question.crs);
  if (not crs) {
    return PlaceAnswer{
        .asked = question, .first = first, .fault = fault_of(crs.error())};
  }
  const io::CrsKind kind = crs->kind;
  return places_in_netcdf(
      {.asked = question, .crs = *std::move(crs), .first = first}, kind, path,
      ctx);
}

/// `form` with the answer to its question.
[[nodiscard]] std::expected<view::RunForm, io::Error> with_places(
    view::RunForm form, const std::filesystem::path& path,
    const io::ReadContext& ctx) {
  const auto question = view::question_of(form);
  if (not question) {
    return form;
  }
  const auto& found = std::get<view::NetcdfRun>(form.file).found;
  return netcdf_places(path, *question, found.first, ctx)
      .transform([&](PlaceAnswer places) {
        form.places = std::move(places);
        return std::move(form);
      });
}

[[nodiscard]] bool fits(const view::RunForm& form) {
  return form.places and not form.places->fault;
}

}  // namespace

std::expected<view::RunForm, io::Error> inspect_ascii_run(
    const std::filesystem::path& path, const view::RunAnswers& answers,
    const io::ReadContext& /*ctx*/) {
  return io::read_adcirc_ascii_outline(path).and_then(
      [&](const io::AdcircAsciiOutline& found)
          -> std::expected<view::RunForm, io::Error> {
        const std::size_t columns = found.header.columns;
        if (view::kinds_of(columns).empty()) {
          return std::unexpected{io::Error{
              io::FormatError{.code = io::FormatErrc::wrong_column_count,
                              .subject = std::to_string(columns)}}};
        }
        return view::run_form(
            view::AsciiRun{
                .found = found,
                .kind = view::likely_kind(path.filename().string(), columns)},
            answers);
      });
}

std::expected<view::RunForm, io::Error> inspect_netcdf_run(
    const std::filesystem::path& path, const view::RunAnswers& answers,
    const io::ReadContext& ctx) {
  const auto found = io::outline_adcirc_netcdf(path, ctx);
  if (not found) {
    return std::unexpected{found.error()};
  }
  const auto in_crs = [&](std::string crs) {
    view::RunForm form =
        view::run_form(view::NetcdfRun{.found = *found}, answers);
    form.run.crs = std::move(crs);
    return with_places(std::move(form), path, ctx);
  };
  auto form = in_crs(answers.crs);
  const std::string usual = view::first_answers().crs;
  if (not form or fits(*form) or answers.crs == usual) {
    return form;
  }
  auto in_degrees = in_crs(usual);
  return not in_degrees or fits(*in_degrees) ? in_degrees : form;
}

std::expected<PlaceAnswer, io::Error> find_places(
    const std::filesystem::path& path, const PlaceQuestion& question,
    const io::ReadContext& ctx) {
  if (question.station_file) {
    auto crs = io::crs_info(question.crs);
    if (not crs) {
      return PlaceAnswer{.asked = question, .fault = fault_of(crs.error())};
    }
    const io::CrsKind kind = crs->kind;
    return places_in_station_file({.asked = question, .crs = *std::move(crs)},
                                  kind, *question.station_file, ctx);
  }
  const auto found = io::outline_adcirc_netcdf(path, ctx);
  if (not found) {
    return with_fault({.asked = question}, Fault{found.error()});
  }
  return netcdf_places(path, question, found->first, ctx);
}

}  // namespace mov::app
