// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "adcirc_run.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <functional>
#include <numeric>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/ascii.hpp"
#include "mov/core/geo.hpp"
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
constexpr double far_from_centre = 45.0;
constexpr double near_centre = 20.0;

bool all_latitudes(std::span<const double> values) {
  return std::ranges::all_of(values, [](double v) {
    return v >= southernmost_sea and v <= max_latitude;
  });
}

double mean(std::span<const double> values) {
  return std::reduce(values.begin(), values.end(), 0.0) /
         static_cast<double>(values.size());
}

double degrees_between(core::Xy a, core::Xy b) {
  return std::hypot(a.x - b.x, a.y - b.y);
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
  if (run.coordinates() != AdcircCoordinates::spherical or x.empty() or
      y.empty() or not all_latitudes(x)) {
    return StationAxes::as_written;
  }
  if (not all_latitudes(y)) {
    return StationAxes::exchanged;
  }
  if (not run.centre) {
    return StationAxes::as_written;
  }
  const core::Xy middle{.x = mean(x), .y = mean(y)};
  const double written = degrees_between(middle, *run.centre);
  const double other =
      degrees_between({.x = middle.y, .y = middle.x}, *run.centre);
  if (other >= written) {
    return StationAxes::as_written;
  }
  const bool clear = run.ics == 2 and written > far_from_centre and
                     other <= near_centre and other < written / 2.0;
  return clear ? StationAxes::exchanged : StationAxes::uncertain;
}

Read<AdcircColumns> adcirc_columns(const AdcircRun& run, AdcircKind kind,
                                   std::optional<std::string_view> units) {
  const std::string_view text =
      core::ascii::trim(units.value_or(std::string_view{}));
  const bool english = std::ranges::contains(english_units, text);
  const bool metric = std::ranges::contains(metric_units, text);
  const bool stress = run.nws ? is_stress_forcing(*run.nws)
                              : std::ranges::contains(stress_units, text);
  Read<AdcircColumns> out{
      .value = {.units = english ? AdcircUnits::english : AdcircUnits::metric,
                .wind = kind == AdcircKind::wind and stress
                            ? AdcircWind::stress
                            : AdcircWind::velocity},
      .warnings = {}};
  if (not text.empty() and not english and not metric) {
    out.warnings.push_back(
        {.code = WarningCode::unrecognized_unit, .subject = subject_of(text)});
  }
  return out;
}

}  // namespace mov::io::detail
