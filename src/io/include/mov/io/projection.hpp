// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <variant>

#include "mov/core/geo.hpp"
#include "mov/io/warning.hpp"

namespace mov::io {

// Projection runs at the read boundary: a reader turns the points
// of a file's own CRS into WGS84 Locations once, and the core never sees
// another CRS. PROJ is a private dependency of mov_io; no PROJ header is
// public.

enum class ProjectionErrc : std::uint8_t {
  unknown_crs,       // no geographic or projected CRS has this EPSG code
  transform_failed,  // no usable transformation, or it failed for this point
  database_unavailable,  // PROJ cannot open its database (proj.db)
};

/// What the coordinates of a CRS are: angles on the ellipsoid (a PROJ
/// geographic 2D or 3D CRS, whatever the datum: EPSG:4326, 4269, ...) or
/// distances on a map projection. Vector components of a model on a projected
/// grid point along the grid's axes, not east and north (rotating them by the
/// meridian convergence is deferred).
enum class CrsKind : std::uint8_t { geographic, projected };

struct ProjectionError {
  ProjectionErrc code;
  core::Epsg crs;
  friend constexpr bool operator==(const ProjectionError&,
                                   const ProjectionError&) = default;
};

/// A projection failure, or a result PROJ computed that is not a Location
/// (outside the latitude range, or not finite).
using ToLocationError = std::variant<ProjectionError, core::LocationError>;

/// Where PROJ finds proj.db. An application calls this once at startup, before
/// any projection, with the directory of the database it ships (the build
/// tree's copy is no use on a user's machine). The environment variable
/// `MOV_PROJ_DATA`, when set and not empty, overrides it: that is the
/// escape hatch of a user or a test. With either, PROJ opens exactly
/// `<dir>/proj.db`; if that is missing or not a database, a projection that
/// needs it is `database_unavailable`. Neither PROJ's default location nor
/// the copy of proj.db a static PROJ carries inside the library stands in for
/// it: that would hide a package that lacks its database. With neither,
/// PROJ looks where it was built to look (and in its own `PROJ_DATA`). Set
/// once: the first call wins and later ones are ignored. Safe to call from
/// any thread, but a Projector reads the setting only when it is made.
void set_projection_data_dir(const std::filesystem::path& dir);

/// Calls set_projection_data_dir(dir) if `dir` holds a proj.db file and
/// returns whether it did. Otherwise it changes nothing and PROJ keeps its
/// defaults: a build tree whose executable has no staged copy runs on with
/// the database PROJ was built to find. The application and metocean-data
/// call it at startup with the directory their package puts proj.db in
/// (docs/packaging.md, PROJ data), and ignore the result. A package that
/// lacks its database therefore starts anyway; the application's
/// `--self-test` (check_projection_database in src/ui/self_test.cpp) is
/// what catches it. `MOV_PROJ_DATA` still overrides the directory.
[[nodiscard]] bool use_projection_data_dir_if_present(
    const std::filesystem::path& dir);

/// The proj.db a Projector made now would use (after the rules of
/// set_projection_data_dir), or nullopt when PROJ has no usable database.
/// For diagnostics such as the application's self-test.
[[nodiscard]] std::optional<std::filesystem::path> projection_database_path();

/// How good the transformations a Projector has used were. PROJ chooses an
/// operation per point (by the area of use) and tells which only at a cost
/// of about 200 microseconds, a few hundred times the point itself, so the
/// operation is asked for a sample: each of the first 256 points, then one in
/// 64. A file of up to 256 stations is therefore checked entirely.
struct ProjectionAccuracy {
  std::size_t points{};          // points converted
  std::size_t sampled_points{};  // of those, the ones whose operation was asked
  std::size_t ballpark_points{};  // of the sampled, converted by a ballpark one
  /// The largest accuracy in meters that PROJ states for an operation used
  /// by a sampled point; nullopt when none states one.
  std::optional<double> worst_stated_m{};
};

/// A coordinate transformation from one EPSG CRS to WGS84, built once and
/// used for many points. Coordinates are in the order of the file's own
/// variables, x then y (easting then northing, or longitude then latitude),
/// whatever axis order the EPSG definition has; EPSG:4326 is the identity.
///
/// Not thread-safe, even for the const-looking queries: PROJ keeps state in
/// the context. Use one Projector per thread.
class Projector {
 public:
  [[nodiscard]] static std::expected<Projector, ProjectionError> make(
      core::Epsg crs);

  Projector(Projector&&) noexcept;
  Projector& operator=(Projector&&) noexcept;
  Projector(const Projector&) = delete;
  Projector& operator=(const Projector&) = delete;
  ~Projector();

  [[nodiscard]] core::Epsg crs() const noexcept { return crs_; }
  [[nodiscard]] CrsKind kind() const noexcept { return kind_; }

  /// Longitudes in [0, 360] are normalized like Location::make does.
  [[nodiscard]] std::expected<core::Location, ToLocationError> to_location(
      core::Xy p);

  /// What the points converted so far were transformed with. EPSG:4326 is
  /// exact and always reports zeros.
  [[nodiscard]] const ProjectionAccuracy& accuracy() const noexcept {
    return accuracy_;
  }

  /// The `crs_approximate` warning a reader emits after converting its points:
  /// present when a sampled point went through a ballpark transformation (a
  /// datum shift PROJ could not do with a grid) or the stated accuracy is worse
  /// than a meter. Its subject is the CRS, its count the number of points
  /// converted.
  [[nodiscard]] std::optional<Warning> approximation_warning() const;

 private:
  struct Impl;
  Projector(core::Epsg crs, CrsKind kind, std::unique_ptr<Impl> impl) noexcept;

  [[nodiscard]] std::expected<core::Xy, ProjectionError> project(core::Xy p);

  core::Epsg crs_;
  CrsKind kind_;
  std::unique_ptr<Impl> impl_;  // null for EPSG:4326
  ProjectionAccuracy accuracy_;
};

/// The kind of `crs` (EPSG:4326 without building anything; another code builds
/// a Projector). Errors are Projector::make's.
[[nodiscard]] std::expected<CrsKind, ProjectionError> crs_kind(core::Epsg crs);

/// The part of the world a CRS is for, in degrees; `west` is east of `east`
/// when it is across the 180th meridian.
struct AreaOfUse {
  double west;
  double south;
  double east;
  double north;
  [[nodiscard]] constexpr bool contains(core::Location at) const noexcept {
    const bool from_west = at.lon() >= west;
    const bool to_east = at.lon() <= east;
    return at.lat() >= south and at.lat() <= north and
           (west <= east ? from_west and to_east : from_west or to_east);
  }
  friend constexpr bool operator==(const AreaOfUse&,
                                   const AreaOfUse&) = default;
};

/// What a CRS is called and what its coordinates are.
struct CrsInfo {
  /// As the EPSG has it: "WGS 84", "NAD83 / UTM zone 16N".
  std::string name;
  CrsKind kind;
  /// None when the EPSG does not say it, or of the whole world. It does not
  /// tell one UTM zone from another: the coordinates of each lie in the strip
  /// of whichever zone they are read in.
  std::optional<AreaOfUse> area{};
  friend bool operator==(const CrsInfo&, const CrsInfo&) = default;
};
/// EPSG:4326 without PROJ. Errors: `unknown_crs`, `database_unavailable`.
[[nodiscard]] std::expected<CrsInfo, ProjectionError> crs_info(core::Epsg crs);

/// The WGS84 Location of a point in its own CRS. EPSG:4326 takes a fast path
/// that never builds a Projector; any other code builds one for this call (a
/// few milliseconds: it opens the database and plans the transformation). A
/// reader with more than a handful of points holds a Projector instead, and
/// reports its approximation_warning().
[[nodiscard]] std::expected<core::Location, ToLocationError> to_location(
    const core::NativePoint& p);

}  // namespace mov::io
