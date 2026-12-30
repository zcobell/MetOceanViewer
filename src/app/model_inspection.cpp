// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/model_inspection.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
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
#include "mov/view/run_answers.hpp"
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

[[nodiscard]] bool has(const std::vector<io::Warning>& warnings,
                       io::WarningCode code) {
  return std::ranges::contains(warnings, code, &io::Warning::code);
}

/// `answer` with where `stations`, given in `crs`, are and what `told` says of
/// that.
[[nodiscard]] PlaceAnswer placed(PlaceAnswer answer, const io::CrsInfo& crs,
                                 const std::vector<core::FileStation>& stations,
                                 const std::vector<io::Warning>& told) {
  using enum io::WarningCode;
  const auto longitude = [](const core::FileStation& station) {
    return station.location.lon();
  };
  answer.stations = stations.size();
  answer.placed = first_place(stations);
  answer.exchanged = answer.asked.axes == io::AxisOrder::exchanged or
                     has(told, station_axes_exchanged) or
                     has(told, station_axes_judged_exchanged);
  answer.either_order =
      crs.kind == io::CrsKind::geographic and
      std::ranges::all_of(
          stations, [](double at) { return std::abs(at) <= 90.0; }, longitude);
  constexpr std::array doubtful{station_axes_judged_exchanged,
                                station_axes_uncertain, crs_mismatch};
  answer.doubts = core::to_vector(
      told | std::views::filter([&](const io::Warning& warning) {
        return std::ranges::contains(doubtful, warning.code);
      }));
  if (const auto& area = crs.area) {
    answer.outside = static_cast<std::size_t>(
        std::ranges::count_if(stations, [&](const core::FileStation& station) {
          return not area->contains(station.location);
        }));
  }
  return answer;
}

/// Adds what the station file `file` says to `answer`, whose system is `crs`.
[[nodiscard]] Answer places_in_station_file(PlaceAnswer answer,
                                            const io::CrsInfo& crs,
                                            const std::filesystem::path& file,
                                            const io::ReadContext& ctx) {
  const auto outline = io::read_adcirc_station_outline(file);
  if (not outline) {
    return with_fault(std::move(answer), Fault{outline.error()});
  }
  answer.stations = outline->stations;
  answer.first = outline->first;
  if (outline->first) {
    if (auto fault = misfit(crs.kind, *outline->first)) {
      return with_fault(std::move(answer), *std::move(fault));
    }
  }
  auto stations = io::read_adcirc_station_file(file, answer.asked.crs, ctx,
                                               answer.asked.axes);
  if (not stations) {
    return with_fault(std::move(answer),
                      station_file_fault(std::move(stations).error()));
  }
  return placed(std::move(answer), crs, stations->value, stations->warnings);
}

/// The same of the netCDF file at `path`, of which `answer` has the first
/// station.
[[nodiscard]] Answer places_in_netcdf(PlaceAnswer answer,
                                      const io::CrsInfo& crs,
                                      const std::filesystem::path& path,
                                      const io::ReadContext& ctx) {
  if (answer.first) {
    if (auto fault = misfit(crs.kind, *answer.first)) {
      return with_fault(std::move(answer), *std::move(fault));
    }
  }
  auto found = io::inspect_adcirc_netcdf(
      path, {.crs = answer.asked.crs, .axes = answer.asked.axes}, ctx);
  if (not found) {
    return with_fault(std::move(answer), fault_of(std::move(found).error()));
  }
  return placed(std::move(answer), crs, found->value.stations, found->warnings);
}

/// `form` with the answer to its question, if it has one.
[[nodiscard]] std::expected<view::RunForm, io::Error> with_places(
    view::RunForm form, const std::filesystem::path& path,
    const io::ReadContext& ctx) {
  const auto question = view::question_of(form);
  if (not question) {
    return form;
  }
  return find_places(path, *question, view::first_station_of(form), ctx)
      .transform([&](PlaceAnswer places) {
        form.places = std::move(places);
        return std::move(form);
      });
}

[[nodiscard]] bool fits(const view::RunForm& form) {
  return form.places and not form.places->fault;
}
/// Whether the file says itself that it is in the system it was tried in.
[[nodiscard]] bool says_so(const view::RunForm& form) {
  return form.places and not form.places->fault and
         not has(form.places->doubts, io::WarningCode::crs_mismatch);
}

}  // namespace

std::expected<view::RunForm, io::Error> inspect_ascii_run(
    const std::filesystem::path& path, const KnownOfRun& known,
    const io::ReadContext& ctx) {
  if (ctx.stop.stop_requested()) {
    return std::unexpected{io::Error{io::Cancelled{}}};
  }
  return io::read_adcirc_ascii_outline(path).and_then(
      [&](const io::AdcircAsciiOutline& found)
          -> std::expected<view::RunForm, io::Error> {
        const std::size_t columns = found.header.columns;
        if (view::kinds_of(columns).empty()) {
          return std::unexpected{io::Error{
              io::FormatError{.code = io::FormatErrc::wrong_column_count,
                              .subject = std::to_string(columns)}}};
        }
        view::RunForm form{
            .file = view::AsciiRun{.found = found,
                                   .kind = view::likely_kind(
                                       path.filename().string(), columns)},
            .run = known.proposed};
        return known.seed
                   ? with_places(view::seeded(std::move(form), *known.seed),
                                 path, ctx)
                   : form;
      });
}

std::expected<view::RunForm, io::Error> inspect_netcdf_run(
    const std::filesystem::path& path, const KnownOfRun& known,
    const io::ReadContext& ctx) {
  const auto found = io::outline_adcirc_netcdf(path, ctx);
  if (not found) {
    return std::unexpected{found.error()};
  }
  const view::RunForm form{.file = view::NetcdfRun{.found = *found},
                           .run = known.proposed};
  const auto in = [&](view::Answer<std::string> crs) {
    view::RunForm tried = form;
    tried.run.crs = std::move(crs);
    return with_places(std::move(tried), path, ctx);
  };
  auto degrees = in(view::first_answers().crs);
  if (not degrees) {
    return degrees;
  }
  if (says_so(*degrees)) {
    degrees->run.crs.by = view::AnsweredBy::file;
  }
  if (known.seed) {
    auto seeded = view::seeded(*degrees, *known.seed);
    return view::places_of(seeded) != nullptr
               ? seeded
               : with_places(std::move(seeded), path, ctx);
  }
  if (says_so(*degrees) or known.proposed.crs == view::first_answers().crs) {
    return degrees;
  }
  auto proposed = in(known.proposed.crs);
  return not proposed or fits(*proposed) ? proposed : degrees;
}

std::expected<PlaceAnswer, io::Error> find_places(
    const std::filesystem::path& path, const PlaceQuestion& question,
    std::optional<core::Xy> first, const io::ReadContext& ctx) {
  const auto crs = io::crs_info(question.crs);
  if (not crs) {
    return PlaceAnswer{
        .asked = question, .first = first, .fault = fault_of(crs.error())};
  }
  PlaceAnswer answer{.asked = question, .crs = *crs, .first = first};
  return question.station_file
             ? places_in_station_file(std::move(answer), *crs,
                                      *question.station_file, ctx)
             : places_in_netcdf(std::move(answer), *crs, path, ctx);
}

}  // namespace mov::app
