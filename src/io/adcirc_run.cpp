// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "adcirc_run.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/detail/adcirc_schema.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/read.hpp"
#include "mov/io/warning.hpp"

namespace mov::io::detail {

namespace {

// A global attribute of one number of type T; an attribute of another type or
// length says nothing.
template <nc::Numeric T>
std::expected<std::optional<T>, Error> global_number(const nc::File& file,
                                                     nc::NcNameRef name) {
  const auto numbers = file.numeric_att<T>(nc::global, name);
  if (numbers) {
    return *numbers and (*numbers)->size() == 1
               ? std::optional<T>{(*numbers)->front()}
               : std::nullopt;
  }
  const auto* fault = std::get_if<WrapperFault>(&numbers.error().status);
  if (fault != nullptr and (*fault == WrapperFault::type_mismatch or
                            *fault == WrapperFault::count_mismatch)) {
    return std::optional<T>{};
  }
  return std::unexpected{Error{numbers.error()}};
}

// ---- longitude and latitude ------------------------------------------------

constexpr double max_latitude = 90.0;
constexpr double southernmost_sea = -86.0;
constexpr double full_circle = 360.0;
constexpr double far_from_centre = 45.0;
constexpr double near_centre_in_mesh = 20.0;
constexpr double near_any_centre = 5.0;

// The usual center of a run with a rotated pole, in rotated coordinates.
constexpr core::Xy rotated_centre{.x = 0.0, .y = 45.0};

// A fill value or a NaN is not a position.
bool is_position(core::Xy p) {
  return std::abs(p.x) <= full_circle and std::abs(p.y) <= full_circle;
}

bool may_be_latitude(double v) {
  return v >= southernmost_sea and v <= max_latitude;
}

core::Xy middle_of(std::span<const core::Xy> points) {
  const core::Xy sum = std::ranges::fold_left(
      points, core::Xy{.x = 0.0, .y = 0.0}, [](core::Xy a, core::Xy b) {
        return core::Xy{.x = a.x + b.x, .y = a.y + b.y};
      });
  const auto n = static_cast<double>(points.size());
  return {.x = sum.x / n, .y = sum.y / n};
}

// Longitudes may be in -180 to 180 or in 0 to 360 degrees.
double degrees_between(core::Xy a, core::Xy b) {
  return std::hypot(std::remainder(a.x - b.x, full_circle), a.y - b.y);
}

// The attribute was converted from radians.
bool is_rotated_centre(core::Xy centre) {
  constexpr double rounding = 1e-6;
  return degrees_between(centre, rotated_centre) <= rounding;
}

// ---- units and the wind file -----------------------------------------------

// Every unit text of a version of ADCIRC. "m s-2" is a speed of version 51,
// "m2 s-2" and "ft s-2" the wind stress.
constexpr std::array<std::string_view, 6> metric_units{
    "m", "m s-1", "m s-2", "m2 s-2", "meters of water", "unitless"};
constexpr std::array<std::string_view, 3> english_units{"ft", "ft s-1",
                                                        "ft s-2"};
constexpr std::array<std::string_view, 2> stress_units{"m2 s-2", "ft s-2"};

// NWS 1, 2 and 7 read a wind stress. (Waves and ice add hundreds and thousands
// to NWS; most versions take them off before they write it.)
bool is_stress_forcing(int nws) {
  const int wind = std::abs(nws % 100);
  return wind == 1 or wind == 2 or wind == 7;
}

}  // namespace

std::optional<AdcircCoordinates> AdcircRun::coordinates() const noexcept {
  const int code = ics.value_or(0);
  if (code == 1) {
    return AdcircCoordinates::cartesian;
  }
  if (code == 2 or (code >= 20 and code <= 24)) {
    return AdcircCoordinates::spherical;
  }
  return std::nullopt;
}

std::expected<AdcircRun, Error> read_adcirc_run(const nc::File& file) {
  const auto ics = global_number<std::int32_t>(file, "ics");
  if (not ics) {
    return std::unexpected{ics.error()};
  }
  const auto nws = global_number<std::int32_t>(file, "nws");
  if (not nws) {
    return std::unexpected{nws.error()};
  }
  const auto lon = global_number<double>(file, "slam0");
  if (not lon) {
    return std::unexpected{lon.error()};
  }
  const auto lat = global_number<double>(file, "sfea0");
  if (not lat) {
    return std::unexpected{lat.error()};
  }
  const core::Xy centre{.x = lon->value_or(NAN), .y = lat->value_or(NAN)};
  return AdcircRun{.ics = *ics,
                   .nws = *nws,
                   .centre = std::isfinite(centre.x) and std::isfinite(centre.y)
                                 ? std::optional{centre}
                                 : std::nullopt};
}

StationAxes station_axes(const AdcircRun& run, std::span<const double> x,
                         std::span<const double> y) {
  const std::optional<AdcircCoordinates> coordinates = run.coordinates();
  if (coordinates == AdcircCoordinates::cartesian) {
    return StationAxes::as_written;
  }
  const std::vector<core::Xy> stations = core::to_vector(
      std::views::zip(x, y) | std::views::transform([](const auto& pair) {
        return core::Xy{.x = std::get<0>(pair), .y = std::get<1>(pair)};
      }) |
      std::views::filter(is_position));
  if (stations.empty() or
      not std::ranges::all_of(stations, may_be_latitude, &core::Xy::x)) {
    return StationAxes::as_written;
  }
  if (not std::ranges::all_of(stations, may_be_latitude, &core::Xy::y)) {
    return StationAxes::exchanged;
  }
  if (not coordinates or not run.centre or is_rotated_centre(*run.centre)) {
    return StationAxes::uncertain;
  }
  const core::Xy middle = middle_of(stations);
  const double written = degrees_between(middle, *run.centre);
  const double other =
      degrees_between({.x = middle.y, .y = middle.x}, *run.centre);
  const double at_centre = run.ics == 2 ? near_centre_in_mesh : near_any_centre;
  if (written <= at_centre and other > far_from_centre) {
    return StationAxes::as_written;
  }
  if (other <= at_centre and written > far_from_centre) {
    return StationAxes::judged_exchanged;
  }
  return StationAxes::uncertain;
}

StationAxes station_list_axes(std::span<const double> x,
                              std::span<const double> y) {
  constexpr double few_are_south_of = -60.0;
  const StationAxes axes = station_axes(
      {.ics = std::nullopt, .nws = std::nullopt, .centre = std::nullopt}, x, y);
  const bool far_south = std::ranges::all_of(
      y, [](double latitude) { return latitude < few_are_south_of; });
  return axes == StationAxes::uncertain and not far_south
             ? StationAxes::as_written
             : axes;
}

bool are_exchanged(StationAxes axes) noexcept {
  return axes == StationAxes::exchanged or
         axes == StationAxes::judged_exchanged;
}

std::optional<Warning> axes_warning(StationAxes axes, std::size_t stations) {
  const auto of = [stations](WarningCode code) {
    return Warning{.code = code, .subject = {}, .count = stations};
  };
  switch (axes) {
    case StationAxes::as_written:
      return std::nullopt;
    case StationAxes::exchanged:
      return of(WarningCode::station_axes_exchanged);
    case StationAxes::judged_exchanged:
      return of(WarningCode::station_axes_judged_exchanged);
    case StationAxes::uncertain:
      return of(WarningCode::station_axes_uncertain);
  }
  std::unreachable();  // the switch is total
}

Read<AdcircColumns> adcirc_columns(const AdcircRun& run, AdcircKind kind,
                                   std::optional<std::string_view> units) {
  const std::string_view text =
      core::ascii::trim(units.value_or(std::string_view{}));
  const bool english = std::ranges::contains(english_units, text);
  const bool metric = std::ranges::contains(metric_units, text);
  const bool stress = run.nws ? is_stress_forcing(*run.nws)
                              : std::ranges::contains(stress_units, text);
  // putUnitsAttribute labels by G; the wind is read, or made, in m s-1.
  const bool mislabelled = kind == AdcircKind::wind and not stress and english;
  Read<AdcircColumns> out{
      .value = {.units = english and not mislabelled ? AdcircUnits::english
                                                     : AdcircUnits::metric,
                .wind = kind == AdcircKind::wind and stress
                            ? AdcircWind::stress
                            : AdcircWind::velocity},
      .warnings = {}};
  if (not text.empty() and not english and not metric) {
    out.warnings.push_back(
        {.code = WarningCode::unrecognized_unit, .subject = subject_of(text)});
  }
  if (mislabelled) {
    out.warnings.push_back(
        {.code = WarningCode::wind_unit_ignored, .subject = subject_of(text)});
  }
  return out;
}

}  // namespace mov::io::detail
