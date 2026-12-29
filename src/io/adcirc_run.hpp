// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What an ADCIRC netCDF file says about the run that wrote it, in the global
// attributes ADCIRC copies from its fort.15, and what follows from it for the
// stations and the columns. Which version writes what, and where in its
// sources: docs/model-formats.md. Private to mov::io.

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>

#include "mov/core/geo.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/detail/adcirc_schema.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/read.hpp"
#include "mov/io/warning.hpp"

namespace mov::io::detail {

/// The kind of coordinates of a run (`ics`).
enum class AdcircCoordinates : std::uint8_t {
  cartesian,  // 1
  spherical,  // 2, and 20 to 24 (other map projections of the equations)
};

struct AdcircRun {
  /// The global `ics`; nullopt when absent, no single int, or a value ADCIRC
  /// does not have. (A rotated pole, a negative ICS, is written as its
  /// magnitude.)
  std::optional<int> ics;
  /// The global `nws`, the meteorological forcing.
  std::optional<int> nws;
  /// The globals `slam0`, `sfea0`: longitude (x) and latitude (y) of the
  /// center of the projection; nullopt unless both are there and finite.
  std::optional<core::Xy> centre;

  /// nullopt: the file does not say.
  [[nodiscard]] std::optional<AdcircCoordinates> coordinates() const noexcept;
};

[[nodiscard]] std::expected<AdcircRun, Error> read_adcirc_run(
    const nc::File& file);

/// Which of `x` and `y` holds the longitudes, and how that is known.
enum class StationAxes : std::uint8_t {
  as_written,        // `x`
  exchanged,         // `y`: `y` has values that are no latitude
  judged_exchanged,  // `y`, by the center of the run's projection
  uncertain,         // the file does not tell
};

/// Whether the coordinates of stations in degrees are exchanged, as serial
/// spherical runs of ADCIRC write them (its readStations is called with the
/// arrays of longitudes and latitudes the wrong way round; adcprep, which
/// creates the files of a parallel run, is right). The attributes say nothing
/// of it, so the values must. Of the stations that have both coordinates
/// (finite, and within 360 degrees):
///  - an `x` outside -86 to 90 degrees is no latitude (nothing south of that
///    is sea): as written;
///  - else a `y` outside them is none either: exchanged;
///  - else the center of the run's projection decides, when the middle of the
///    stations is near it one way round and over 45 degrees from it the other.
///    Near is 20 degrees for `ics` 2, whose center is by convention a point in
///    the mesh, and 5 for the others, whose center may be anywhere;
///  - else it is uncertain. So it is without a center, and with the center
///    (0, 45): that is the usual one of a run with a rotated pole, in rotated
///    coordinates, and such a run cannot be told from another (ADCIRC writes
///    the magnitude of its negative ICS), and of a run that does not say its
///    coordinates, whose center is of an unknown projection.
/// A Cartesian run is as written.
[[nodiscard]] StationAxes station_axes(const AdcircRun& run,
                                       std::span<const double> x,
                                       std::span<const double> y);

/// The same of a list of stations, which has the longitudes first by its
/// format and says nothing else. Exchanged when only the second coordinates can
/// be longitudes; uncertain when both can be either and the stations, as
/// written, would all be south of 60 degrees south, where few are (the list of
/// a coast at 60 to 86 degrees west with the latitude first). Any other list is
/// as written: the longitudes of the western Atlantic and of Europe could be
/// latitudes, and that is no reason to doubt the format.
[[nodiscard]] StationAxes station_list_axes(std::span<const double> x,
                                            std::span<const double> y);

[[nodiscard]] bool are_exchanged(StationAxes axes) noexcept;
/// The warning that goes with `axes` of `stations` stations; none for those
/// certainly as written.
[[nodiscard]] std::optional<Warning> axes_warning(StationAxes axes,
                                                  std::size_t stations);

/// The columns of an output of `kind` whose first data variable has the
/// `units` text given (nullopt: none).
///
/// A run in English units (its G is in ft s-2) writes "ft" where it means
/// feet. The rest of the text is not to be relied on (version 51 gives a speed
/// in "m s-2"), so only the system of units is taken from it; a text that is
/// none of ADCIRC's is an `unrecognized_unit` warning and read as metric.
/// Wind speeds are in m s-1 also in such a run: the label "ft s-1" follows G,
/// the wind does not, and is a `wind_unit_ignored` warning.
///
/// The wind file holds a wind stress instead (m2 s-2: over the density of
/// water) when the run is driven by one: `nws` 1, 2 or 7. A file without `nws`
/// is judged by its units.
[[nodiscard]] Read<AdcircColumns> adcirc_columns(
    const AdcircRun& run, AdcircKind kind,
    std::optional<std::string_view> units);

}  // namespace mov::io::detail
