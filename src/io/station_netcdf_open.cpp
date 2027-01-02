// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Opening a v5 station netCDF file (docs/station-netcdf.md section 12, the v5
// column): the header (format, version, conventions), the structure (which
// variable is what, the layout, the wet/dry status variables), the CRS, the
// stations with their sample counts, and the schema. Everything a catalog
// holds; the samples are station_netcdf_samples.cpp's.

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "model_netcdf.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/units.hpp"
#include "mov/core/utf8.hpp"
#include "mov/io/detail/table_error.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/read.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/warning.hpp"
#include "station_netcdf_format.hpp"
#include "station_netcdf_v5.hpp"

namespace mov::io::detail::station_nc {

namespace {

namespace sn = ::mov::io::detail::station_nc;

// ---- the header (SN 12.1, 13)
// ----------------------------------------------------

std::expected<void, Error> check_format(const nc::File& file) {
  return optional_text(file, nc::global, "metoceanviewer_format")
      .and_then([](const std::optional<std::string>& text)
                    -> std::expected<void, Error> {
        if (text != station_nc_format) {
          return fail(format_error(FormatErrc::not_this_format,
                                   ":metoceanviewer_format"));
        }
        return {};
      });
}

std::expected<Read<StationNcVersion>, Error> read_version(
    const nc::File& file) {
  auto text = optional_text(file, nc::global, "metoceanviewer_format_version");
  if (not text) {
    return std::unexpected{std::move(text).error()};
  }
  if (not *text) {
    return fail(format_error(FormatErrc::bad_version,
                             ":metoceanviewer_format_version"));
  }
  const std::string version = subject_of(**text);
  const auto parsed = parse_station_nc_version(**text);
  if (not parsed) {
    return fail(format_error(FormatErrc::bad_version, version));
  }
  if (parsed->major != station_nc_version.major) {
    return fail(format_error(FormatErrc::unsupported_version, version));
  }
  Read<StationNcVersion> out{.value = *parsed, .warnings = {}};
  if (parsed->minor > station_nc_version.minor) {
    out.warnings.push_back(
        {.code = WarningCode::minor_newer, .subject = version});
  }
  return out;
}

/// `Conventions` names CF 1.6 or a later 1.x (CF 2 would be another
/// convention: refused).
std::expected<void, Error> check_conventions(const nc::File& file) {
  auto conventions_att = optional_text(file, nc::global, "Conventions");
  if (not conventions_att) {
    return std::unexpected{std::move(conventions_att).error()};
  }
  if (not *conventions_att) {
    return fail(format_error(FormatErrc::missing_attribute, ":Conventions"));
  }
  const auto cf = parse_cf_conventions(**conventions_att);
  if (not cf or cf->major != 1 or cf->minor < 6) {
    return fail(format_error(FormatErrc::unsupported_version, ":Conventions"));
  }
  return {};
}

std::expected<void, Error> check_feature_type(const nc::File& file) {
  auto feature = optional_text(file, nc::global, "featureType");
  if (not feature) {
    return std::unexpected{std::move(feature).error()};
  }
  if (not *feature) {
    return fail(format_error(FormatErrc::missing_attribute, ":featureType"));
  }
  if (not core::ascii::equal_ignore_case(core::ascii::trim(**feature),
                                         sn::feature_type)) {
    return fail(format_error(FormatErrc::unsupported_layout, ":featureType"));
  }
  return {};
}

std::expected<Read<StationNcVersion>, Error> read_header(const nc::File& file) {
  return check_format(file)
      .and_then([&] { return read_version(file); })
      .and_then([&](Read<StationNcVersion> version) {
        return check_conventions(file)
            .and_then([&] { return check_feature_type(file); })
            .transform([&] { return std::move(version); });
      });
}

// ---- the structure (SN 12.2, 12.3)
// -------------------------------------------------

std::expected<nc::VarInfo, Error> require_named(const Vars& vars,
                                                std::string_view name) {
  auto var = named(vars, name);
  if (not var) {
    return fail(format_error(FormatErrc::missing_variable, std::string{name}));
  }
  return *std::move(var);
}

/// Whether `var` is over exactly these dimensions, in this order.
bool is_over(const nc::VarInfo& var, std::initializer_list<int> dims) {
  return std::ranges::equal(var.dims, dims, {}, &nc::DimInfo::id);
}

bool uses_dim(const nc::VarInfo& var, int dim) {
  return std::ranges::any_of(
      var.dims, [dim](const nc::DimInfo& d) { return d.id == dim; });
}

/// A char variable over (station, length).
std::expected<nc::VarInfo, Error> text_var(nc::VarInfo var,
                                           const nc::DimInfo& station) {
  if (var.type != nc::Type::char_) {
    return fail(
        format_error(FormatErrc::bad_encoding, std::string{var.name.view()}));
  }
  if (var.dims.size() != 2 or var.dims[0].id != station.id) {
    return fail(format_error(FormatErrc::dimension_mismatch,
                             std::string{var.name.view()}));
  }
  return var;
}

/// A variable over (station).
std::expected<nc::VarInfo, Error> instance_var(nc::VarInfo var,
                                               const nc::DimInfo& station) {
  if (not is_over(var, {station.id})) {
    return fail(format_error(FormatErrc::dimension_mismatch,
                             std::string{var.name.view()}));
  }
  return var;
}

/// A v5 file has no unlimited dimension (SN 3); a dimension no variable uses
/// does not matter.
std::expected<void, Error> check_fixed(const Vars& vars) {
  // Not ranges::find over views::join: libc++ 18's find over a join_view
  // whose last inner range is empty reports a match that is not there.
  for (const nc::VarInfo& v : vars) {
    const auto unlimited =
        std::ranges::find(v.dims, true, &nc::DimInfo::unlimited);
    if (unlimited != v.dims.end()) {
      return fail(format_error(FormatErrc::unsupported_layout,
                               std::string{unlimited->name.view()}));
    }
  }
  return {};
}

/// The one variable whose `cf_role` is timeseries_id (SN 12.2).
std::expected<nc::VarInfo, Error> find_station_id(const nc::File& file,
                                                  const Vars& vars,
                                                  const nc::DimInfo& station) {
  std::vector<const nc::VarInfo*> ids;
  for (const nc::VarInfo& v : vars) {
    auto role = optional_text(file, v.name, "cf_role");
    if (not role) {
      return std::unexpected{std::move(role).error()};
    }
    if (role->transform(core::ascii::trim) == "timeseries_id") {
      ids.push_back(&v);
    }
  }
  if (ids.size() != 1) {
    return fail(format_error(FormatErrc::no_station_id, "cf_role"));
  }
  return text_var(*ids.front(), station);
}

/// L1: `time(time)`; L2: `time(station, obs)` with `obs_count(station)`.
std::expected<Timing, Error> timing_of(const Vars& vars, nc::VarInfo time_var,
                                       const nc::DimInfo& station) {
  if (time_var.dims.size() == 1 and
      time_var.dims[0].name == sn::time_dim.view()) {
    nc::DimInfo sample = time_var.dims[0];
    return Timing{.time = std::move(time_var),
                  .layout = StationNcLayout::orthogonal,
                  .sample = std::move(sample),
                  .obs_count = std::nullopt};
  }
  if (time_var.dims.size() != 2 or time_var.dims[0].id != station.id or
      time_var.dims[1].name != sn::obs_dim.view()) {
    return fail(format_error(FormatErrc::unsupported_layout,
                             std::string{time_var.name.view()}));
  }
  auto count =
      require_named(vars, sn::obs_count.view()).and_then([&](nc::VarInfo v) {
        return instance_var(std::move(v), station);
      });
  if (not count) {
    return std::unexpected{std::move(count).error()};
  }
  nc::DimInfo sample = time_var.dims[1];
  return Timing{.time = std::move(time_var),
                .layout = StationNcLayout::incomplete,
                .sample = std::move(sample),
                .obs_count = *std::move(count)};
}

/// The whitespace-separated names in `ancillary_variables` of `var`.
std::expected<std::vector<std::string>, Error> ancillary_names(
    const nc::File& file, const nc::VarInfo& var) {
  return optional_text(file, var.name, "ancillary_variables").transform(words);
}

/// A numeric attribute that must be int8 values: nullopt when absent or of
/// another type (the caller refuses it), other errors propagated.
std::expected<std::optional<std::vector<std::int8_t>>, Error> byte_att(
    const nc::File& file, nc::NcNameRef var, nc::NcNameRef att) {
  auto values = file.numeric_att<std::int8_t>(var, att);
  if (values) {
    return *std::move(values);
  }
  const auto* fault = std::get_if<WrapperFault>(&values.error().status);
  if (fault != nullptr and (*fault == WrapperFault::type_mismatch or
                            *fault == WrapperFault::count_mismatch)) {
    return std::optional<std::vector<std::int8_t>>{};
  }
  return fail(std::move(values).error());
}

/// The wet/dry status variable of SN 8.2, which a v5 file must write
/// exactly: byte, `flag_values` 0 1, `flag_meanings` "dry wet", a _FillValue
/// (if any) that is no flag. Anything else is `bad_flag`.
std::expected<void, Error> check_status(const nc::File& file,
                                        const nc::VarInfo& status) {
  const std::string subject{status.name.view()};
  if (status.type != nc::Type::byte) {
    return fail(format_error(FormatErrc::bad_flag, subject));
  }
  auto meanings = optional_text(file, status.name, "flag_meanings");
  auto values = byte_att(file, status.name, "flag_values");
  auto fill = byte_att(file, status.name, "_FillValue");
  for (const auto* r : {&values, &fill}) {
    if (not *r) {
      return std::unexpected{r->error()};
    }
  }
  if (not meanings) {
    return std::unexpected{std::move(meanings).error()};
  }
  const bool meanings_ok =
      *meanings and
      split_ws(**meanings) == std::vector<std::string_view>{"dry", "wet"};
  const bool values_ok =
      *values == std::vector<std::int8_t>{sn::status_dry, sn::status_wet};
  // Read in place: copying the vector through value_or makes GCC 14 at -O3
  // report a bogus -Warray-bounds in the copy.
  const std::span<const std::int8_t> fills =
      *fill ? std::span<const std::int8_t>{**fill}
            : std::span<const std::int8_t>{};
  const bool fill_ok =
      fills.size() <= 1 and std::ranges::none_of(fills, [](std::int8_t f) {
        return f == sn::status_dry or f == sn::status_wet;
      });
  if (not meanings_ok or not values_ok or not fill_ok) {
    return fail(format_error(FormatErrc::bad_flag, subject));
  }
  return {};
}

/// The candidates' ancillary targets that exist: each must have its data
/// variable's dimensions (bad_ancillary). Returns the targets' names.
std::expected<std::set<std::string, std::less<>>, Error> ancillary_targets(
    const nc::File& file, const Vars& vars,
    std::span<const nc::VarInfo> candidates) {
  std::set<std::string, std::less<>> targets;
  for (const nc::VarInfo& c : candidates) {
    auto names = ancillary_names(file, c);
    if (not names) {
      return std::unexpected{std::move(names).error()};
    }
    for (const std::string& name : *names) {
      const auto target = named(vars, name);
      if (not target) {
        continue;  // a target that is not there is no structure
      }
      if (not std::ranges::equal(target->dims, c.dims, {}, &nc::DimInfo::id,
                                 &nc::DimInfo::id)) {
        return fail(format_error(FormatErrc::bad_ancillary, subject_of(name)));
      }
      targets.insert(name);
    }
  }
  return targets;
}

/// The wet/dry status of `var`: the ancillary target named `<var>_status`,
/// checked. Other ancillary variables (a newer minor version's) are ignored.
std::expected<std::optional<nc::VarInfo>, Error> status_of(
    const nc::File& file, const Vars& vars, const nc::VarInfo& var) {
  auto names = ancillary_names(file, var);
  if (not names) {
    return std::unexpected{std::move(names).error()};
  }
  const std::string expected =
      std::string{var.name.view()} + std::string{sn::status_suffix};
  if (std::ranges::find(*names, expected) == names->end()) {
    return std::optional<nc::VarInfo>{};
  }
  auto status = named(vars, expected);
  if (not status) {
    return std::optional<nc::VarInfo>{};
  }
  return check_status(file, *status).transform([&] { return status; });
}

/// Every variable over the sample dimension must be over (station, sample);
/// those that are and are no ancillary target are the data variables. The
/// variables `not_data` names (`time`, and a daily file's bounds) are no
/// data variables.
std::expected<std::vector<DataVar>, Error> find_data(
    const nc::File& file, const Vars& vars, const nc::DimInfo& station,
    const Timing& timing, std::span<const int> not_data) {
  std::vector<nc::VarInfo> candidates;
  for (const nc::VarInfo& v : vars) {
    if (std::ranges::contains(not_data, v.id) or
        not uses_dim(v, timing.sample.id)) {
      continue;
    }
    if (not is_over(v, {station.id, timing.sample.id})) {
      return fail(format_error(FormatErrc::dimension_mismatch,
                               subject_of(v.name.view())));
    }
    candidates.push_back(v);
  }
  auto targets = ancillary_targets(file, vars, candidates);
  if (not targets) {
    return std::unexpected{std::move(targets).error()};
  }
  std::vector<DataVar> data;
  for (nc::VarInfo& v : candidates) {
    if (targets->contains(v.name.view())) {
      continue;
    }
    auto status = status_of(file, vars, v);
    if (not status) {
      return std::unexpected{std::move(status).error()};
    }
    data.push_back({.var = std::move(v), .status = *std::move(status)});
  }
  if (data.empty()) {
    return fail(format_error(FormatErrc::no_data_variables, ""));
  }
  return data;
}

/// The named instance variables: station_name, lat, lon, station_provider.
std::expected<Instances, Error> find_instances(const Vars& vars,
                                               const nc::DimInfo& station) {
  auto parts = collect(
      [&] {
        return require_named(vars, sn::station_name.view())
            .and_then(
                [&](nc::VarInfo v) { return text_var(std::move(v), station); });
      },
      [&] {
        return require_named(vars, sn::lat.view()).and_then([&](nc::VarInfo v) {
          return instance_var(std::move(v), station);
        });
      },
      [&] {
        return require_named(vars, sn::lon.view()).and_then([&](nc::VarInfo v) {
          return instance_var(std::move(v), station);
        });
      },
      [&]() -> std::expected<std::optional<nc::VarInfo>, Error> {
        auto provider = named(vars, sn::station_provider.view());
        if (not provider) {
          return std::nullopt;
        }
        return text_var(*std::move(provider), station);
      });
  if (not parts) {
    return std::unexpected{std::move(parts).error()};
  }
  auto& [name, lat_var, lon_var, provider] = *parts;
  return Instances{.name = std::move(name),
                   .lat = std::move(lat_var),
                   .lon = std::move(lon_var),
                   .provider = std::move(provider)};
}

// ---- the daily file (SN 16)
// ----------------------------------------------------------------

/// The bounds of a daily file: over the dimensions of `time` and one more of
/// two vertices.
bool bounds_fit(const nc::VarInfo& var, const Timing& timing) {
  const std::vector<nc::DimInfo>& dims = timing.time.dims;
  return var.dims.size() == dims.size() + 1 and
         std::ranges::equal(dims, std::span{var.dims}.first(dims.size()), {},
                            &nc::DimInfo::id, &nc::DimInfo::id) and
         var.dims.back().length == sn::bounds_vertices;
}

/// The variables of a daily file, when `time:time_basis` says it is one:
/// "local_calendar_day" is, any other basis is a cadence this reader does
/// not read.
std::expected<std::optional<DailyVars>, Error> daily_vars(
    const nc::File& file, const Vars& vars, const nc::DimInfo& station,
    const Timing& timing) {
  auto atts = collect(
      [&] { return optional_text(file, timing.time.name, "time_basis"); },
      [&] { return optional_text(file, timing.time.name, "bounds"); });
  if (not atts) {
    return std::unexpected{std::move(atts).error()};
  }
  const auto& [basis, bounds_name] = *atts;
  if (not basis) {
    return std::optional<DailyVars>{};
  }
  if (core::ascii::trim(*basis) != sn::local_calendar_day) {
    return fail(
        format_error(FormatErrc::unsupported_cadence, "time:time_basis"));
  }
  if (not bounds_name) {
    return fail(format_error(FormatErrc::missing_attribute, "time:bounds"));
  }
  const std::string_view cell_var = core::ascii::trim(*bounds_name);
  const std::optional<nc::VarInfo> cells = named(vars, cell_var);
  if (not cells) {
    return fail(
        format_error(FormatErrc::missing_variable, subject_of(cell_var)));
  }
  if (not bounds_fit(*cells, timing)) {
    return fail(
        format_error(FormatErrc::dimension_mismatch, subject_of(cell_var)));
  }
  DailyVars daily{.bounds = *cells, .sublocation = std::nullopt};
  if (auto sensors = named(vars, sn::sublocation.view())) {
    auto checked = text_var(*std::move(sensors), station);
    if (not checked) {
      return std::unexpected{std::move(checked).error()};
    }
    daily.sublocation = *std::move(checked);
  }
  return daily;
}

/// The structure, and a daily file's own variables.
struct Found {
  Structure structure;
  std::optional<DailyVars> daily;
};

std::expected<Found, Error> read_structure(const nc::File& file) {
  auto base =
      collect([&] { return detail::require_dim(file, sn::station_dim); },
              [&] { return file.variables().transform_error(lift<Error>); });
  if (not base) {
    return std::unexpected{std::move(base).error()};
  }
  auto& [station, vars] = *base;
  auto parts = collect(
      [&] {
        return check_station_count(file, station).transform([] { return 0; });
      },
      [&] { return check_fixed(vars).transform([] { return 0; }); },
      [&] { return find_station_id(file, vars, station); },
      [&] { return find_instances(vars, station); },
      [&] {
        return require_named(vars, sn::time.view())
            .and_then([&](nc::VarInfo t) {
              return timing_of(vars, std::move(t), station);
            });
      });
  if (not parts) {
    return std::unexpected{std::move(parts).error()};
  }
  auto& [count, fixed, id, instances, timing] = *parts;
  static_cast<void>(count);
  static_cast<void>(fixed);
  auto daily = daily_vars(file, vars, station, timing);
  if (not daily) {
    return std::unexpected{std::move(daily).error()};
  }
  std::vector<int> not_data{timing.time.id};
  if (*daily) {
    not_data.push_back((*daily)->bounds.id);
  }
  auto data = find_data(file, vars, station, timing, not_data);
  if (not data) {
    return std::unexpected{std::move(data).error()};
  }
  // A daily file holds one series per station (SN 16).
  if (*daily and data->size() > 1) {
    return fail(format_error(FormatErrc::unsupported_layout,
                             subject_of((*data)[1].var.name.view())));
  }
  return Found{.structure = {.vars = std::move(vars),
                             .station = std::move(station),
                             .id = std::move(id),
                             .instances = std::move(instances),
                             .timing = std::move(timing),
                             .data = *std::move(data)},
               .daily = *std::move(daily)};
}

// ---- the CRS (SN 10.1)
// ------------------------------------------------------------

/// The grid_mapping variables the data variables name, in order, distinct.
std::expected<std::vector<std::string>, Error> grid_mappings(
    const nc::File& file, std::span<const DataVar> data) {
  std::vector<std::string> names;
  for (const DataVar& d : data) {
    auto text = optional_text(file, d.var.name, "grid_mapping");
    if (not text) {
      return std::unexpected{std::move(text).error()};
    }
    if (*text) {
      std::string name{core::ascii::trim(**text)};
      if (not std::ranges::contains(names, name)) {
        names.push_back(std::move(name));
      }
    }
  }
  return names;
}

std::expected<Read<core::Epsg>, Error> crs_of(const nc::File& file,
                                              const Structure& s) {
  auto names = grid_mappings(file, s.data);
  if (not names) {
    return std::unexpected{std::move(names).error()};
  }
  if (names->empty()) {
    return Read<core::Epsg>{.value = core::Epsg::wgs84(),
                            .warnings = {{.code = WarningCode::crs_assumed,
                                          .subject = "EPSG:4326"}}};
  }
  if (names->size() > 1) {
    return fail(
        format_error(FormatErrc::unsupported_crs, subject_of(names->at(1))));
  }
  const auto var = named(s.vars, names->front());
  if (not var) {
    return fail(
        format_error(FormatErrc::unsupported_crs, subject_of(names->front())));
  }
  return crs_of_mapping(file, *var);
}

/// What turns the file's lon/lat into Locations: nothing for EPSG:4326, a
/// Projector for another geographic CRS. A projected CRS is refused (SN 10.1).
std::expected<std::optional<Projector>, Error> projector_for(core::Epsg epsg) {
  if (epsg == core::Epsg::wgs84()) {
    return std::optional<Projector>{};
  }
  auto projector = Projector::make(epsg);
  if (not projector) {
    return fail(to_format_error(projector.error(), std::nullopt));
  }
  if (projector->kind() != CrsKind::geographic) {
    return fail(format_error(FormatErrc::unsupported_crs,
                             "EPSG:" + std::to_string(epsg.code())));
  }
  return std::optional<Projector>{*std::move(projector)};
}

// ---- the stations (SN 12.4)
// ---------------------------------------------------------

std::expected<std::vector<core::StationKey>, Error> station_ids(
    const nc::File& file, const nc::VarInfo& var, const StopToken& stop) {
  auto rows = file.read_char_rows(var.name, stop);
  if (not rows) {
    return std::unexpected{std::move(rows).error()};
  }
  const std::string subject{var.name.view()};
  std::vector<core::StationKey> ids;
  ids.reserve(rows->size());
  std::set<std::string, std::less<>> seen;
  for (std::size_t i = 0; i < rows->size(); ++i) {
    std::string text = trimmed(std::move((*rows)[i]));
    if (seen.contains(text)) {
      return fail(
          format_error(FormatErrc::duplicate_station_id, subject_of(text), i));
    }
    auto key = core::StationKey::make(text);
    if (not key) {
      return fail(format_error(key.error() == core::StationKeyError::empty
                                   ? FormatErrc::no_station_id
                                   : FormatErrc::bad_encoding,
                               subject, i));
    }
    seen.insert(std::move(text));
    ids.push_back(*std::move(key));
  }
  return ids;
}

std::expected<std::vector<core::StationText>, Error> station_names(
    const nc::File& file, const nc::VarInfo& var, const StopToken& stop) {
  auto rows = file.read_char_rows(var.name, stop);
  if (not rows) {
    return std::unexpected{std::move(rows).error()};
  }
  return core::traverse(
      std::views::iota(std::size_t{0}, rows->size()),
      [&](std::size_t i) -> std::expected<core::StationText, Error> {
        auto text = core::StationText::make(trimmed(std::move((*rows)[i])));
        if (not text) {
          return fail(format_error(FormatErrc::bad_encoding,
                                   std::string{var.name.view()}, i));
        }
        return *std::move(text);
      });
}

/// The source of each station: UTF-8 without NUL (else bad_encoding); an
/// unknown token is none, with a warning (one per token, counting its
/// stations).
std::expected<Read<std::vector<std::optional<core::DataSource>>>, Error>
station_sources(const nc::File& file, const Structure& s,
                const StopToken& stop) {
  using Sources = std::vector<std::optional<core::DataSource>>;
  Read<Sources> out{.value = Sources(s.station.length), .warnings = {}};
  if (not s.instances.provider) {
    return out;
  }
  const nc::VarInfo& var = *s.instances.provider;
  auto rows = file.read_char_rows(var.name, stop);
  if (not rows) {
    return std::unexpected{std::move(rows).error()};
  }
  std::map<std::string, std::size_t> warning_of;  // where a token's warning is
  for (std::size_t i = 0; i < rows->size(); ++i) {
    const std::string token = trimmed(std::move((*rows)[i]));
    if (token.find('\0') != std::string::npos or
        not core::is_valid_utf8(token)) {
      return fail(format_error(FormatErrc::bad_encoding,
                               std::string{var.name.view()}, i));
    }
    out.value[i] = core::parse_served_source(token);
    if (out.value[i] or token.empty()) {
      continue;
    }
    const auto [known, first] =
        warning_of.try_emplace(subject_of(token), out.warnings.size());
    if (first) {
      out.warnings.push_back(
          {.code = WarningCode::unknown_provider, .subject = known->first});
    } else {
      ++out.warnings[known->second].count;
    }
  }
  return out;
}

std::expected<Read<std::vector<core::FileStation>>, Error> read_stations(
    const nc::File& file, const Structure& s, core::Epsg epsg,
    const StopToken& stop) {
  auto parts =
      collect([&] { return station_ids(file, s.id, stop); },
              [&] { return station_names(file, s.instances.name, stop); },
              [&] { return coordinate(file, s.instances.lat, stop); },
              [&] { return coordinate(file, s.instances.lon, stop); },
              [&] { return station_sources(file, s, stop); },
              [&] { return projector_for(epsg); });
  if (not parts) {
    return std::unexpected{std::move(parts).error()};
  }
  auto& [ids, names, lats, lons, sources, projector] = *parts;
  auto stations = core::traverse(
      std::views::iota(std::size_t{0}, ids.size()),
      [&](std::size_t i) -> std::expected<core::FileStation, Error> {
        return place(lats[i], lons[i], projector, i)
            .transform([&](const Position& position) {
              return core::FileStation{.id = std::move(ids[i]),
                                       .name = std::move(names[i]),
                                       .location = position.location,
                                       .native = position.native,
                                       .source = sources.value[i]};
            });
      });
  if (not stations) {
    return std::unexpected{std::move(stations).error()};
  }
  Read<std::vector<core::FileStation>> out{
      .value = *std::move(stations), .warnings = std::move(sources.warnings)};
  if (projector) {
    if (auto w = projector->approximation_warning()) {
      out.warnings.push_back(*std::move(w));
    }
  }
  return out;
}

// ---- the schema (SN 4.3, 6, 10.2)
// ---------------------------------------------------

/// The quantity a v5 variable name stands for (SN 6: the name is the token):
/// a registry token, or a generic token that is a CF name the format does not
/// use itself (as the writer refuses others). Anything else is
/// invalid_variable_name.
std::expected<core::QuantityId, Error> quantity_of(
    std::string_view token, const std::optional<std::string>& standard_name) {
  if (const auto registry = core::parse_quantity_token(token)) {
    return *registry;
  }
  auto generic = core::GenericQuantity::parse(
      {.token = token, .standard_name = standard_name.value_or("")});
  if (not generic or sn::is_reserved(token)) {
    return fail(
        format_error(FormatErrc::invalid_variable_name, subject_of(token)));
  }
  return *std::move(generic);
}

/// The unit of `units` (parsed_unit): a registry quantity other than
/// `difference` needs one that converts to its canonical unit
/// (noncanonical_unit).
std::expected<Read<std::optional<core::Unit>>, Error> unit_of(
    const core::QuantityId& q, const std::optional<std::string>& text) {
  Read<std::optional<core::Unit>> out = parsed_unit(text);
  const auto* registry = std::get_if<core::Quantity>(&q);
  if (const auto canonical = registry != nullptr
                                 ? core::canonical_unit(*registry)
                                 : std::nullopt) {
    if (not out.value or not core::conversion(*out.value, *canonical)) {
      return fail(format_error(FormatErrc::noncanonical_unit,
                               std::string{core::token(q)}));
    }
  }
  return out;
}

std::expected<Read<core::SeriesMeta>, Error> meta_of(const nc::File& file,
                                                     const nc::VarInfo& var) {
  const std::string_view token = var.name.view();
  auto texts =
      collect([&] { return optional_text(file, var.name, "standard_name"); },
              [&] { return optional_text(file, var.name, "long_name"); },
              [&] { return optional_text(file, var.name, "units"); },
              [&] { return optional_text(file, var.name, "vertical_datum"); });
  if (not texts) {
    return std::unexpected{std::move(texts).error()};
  }
  const auto& [standard_name, long_name, units, datum] = *texts;
  auto quantity = quantity_of(token, standard_name);
  if (not quantity) {
    return std::unexpected{std::move(quantity).error()};
  }
  auto unit = unit_of(*quantity, units);
  if (not unit) {
    return std::unexpected{std::move(unit).error()};
  }
  // The unit's warnings come before the datum's.
  Read<core::SeriesMeta> meta = with_datum(
      core::SeriesMeta::make({.quantity = *std::move(quantity),
                              .label = long_name.value_or(std::string{token}),
                              .unit = std::move(unit->value)}),
      datum, token);
  append(unit->warnings, std::move(meta.warnings));
  meta.warnings = std::move(unit->warnings);
  return meta;
}

std::expected<Read<std::vector<core::SeriesMeta>>, Error> read_schema(
    const nc::File& file, std::span<const DataVar> data) {
  Read<std::vector<core::SeriesMeta>> out{.value = {}, .warnings = {}};
  out.value.reserve(data.size());
  TokenSet tokens;
  for (const DataVar& d : data) {
    auto meta = meta_of(file, d.var);
    if (not meta) {
      return std::unexpected{std::move(meta).error()};
    }
    const std::string token{core::token(meta->value.quantity())};
    if (tokens.contains(token)) {
      return fail(
          format_error(FormatErrc::duplicate_quantity, subject_of(token)));
    }
    // The writer's own rule (writable_token): next to the columns before it,
    // the token is not another's status name nor has a status name taken.
    if (not writable_token(token, tokens)) {
      return fail(
          format_error(FormatErrc::invalid_variable_name, subject_of(token)));
    }
    tokens.insert(token);
    out.value.push_back(std::move(meta->value));
    append(out.warnings, std::move(meta->warnings));
  }
  return out;
}

// ---- the sample counts
// ----------------------------------------------------------------

/// The number of samples of each station: obs_count (SN 12.4) or the length
/// of `time`.
std::expected<std::vector<std::size_t>, Error> sample_counts(
    const nc::File& file, const Structure& s, const StopToken& stop) {
  if (not s.timing.obs_count) {
    return std::vector<std::size_t>(s.station.length, s.timing.sample.length);
  }
  const nc::VarInfo& var = *s.timing.obs_count;
  auto raw = file.read<std::int64_t>(var.name, nc::whole(var), stop);
  if (not raw) {
    return std::unexpected{std::move(raw).error()};
  }
  return core::traverse(
      std::views::iota(std::size_t{0}, raw->size()),
      [&](std::size_t i) -> std::expected<std::size_t, Error> {
        const std::int64_t n = (*raw)[i];
        if (n < 0 or std::cmp_greater(n, s.timing.sample.length)) {
          return fail(format_error(FormatErrc::bad_obs_count,
                                   std::string{var.name.view()}, i));
        }
        return static_cast<std::size_t>(n);
      });
}

// ---- the daily statistic and sublocations (SN 16)
// ------------------------------------------------

/// The statistic of a daily file's data variable: `usgs_statistic_id`, a
/// code with a CF method (one without is a newer minor version's, else
/// unsupported_statistic), whose `cell_methods` are exactly that method's
/// (missing_attribute without them).
std::expected<core::usgs::StatisticId, Error> daily_statistic(
    const nc::File& file, const nc::VarInfo& var, StationNcVersion version) {
  const std::string name{var.name.view()};
  auto atts = collect(
      [&] { return optional_text(file, var.name, "usgs_statistic_id"); },
      [&] { return optional_text(file, var.name, "cell_methods"); });
  if (not atts) {
    return std::unexpected{std::move(atts).error()};
  }
  const auto& [code, methods] = *atts;
  if (not code) {
    return fail(format_error(FormatErrc::missing_attribute,
                             name + ":usgs_statistic_id"));
  }
  const auto statistic = core::usgs::StatisticId::make(*code);
  if (not statistic) {
    return fail(
        format_error(FormatErrc::unsupported_statistic, subject_of(*code)));
  }
  const std::optional<CellMethod> method = daily_cell_method(*statistic);
  if (not method) {
    if (version.minor > station_nc_version.minor) {
      return *statistic;  // a method a newer minor version added
    }
    return fail(
        format_error(FormatErrc::unsupported_statistic, subject_of(*code)));
  }
  if (not methods) {
    return fail(
        format_error(FormatErrc::missing_attribute, name + ":cell_methods"));
  }
  if (*methods != "time: " + std::string{to_string(*method)}) {
    return fail(format_error(FormatErrc::inconsistent_metadata,
                             name + ":cell_methods"));
  }
  return *statistic;
}

/// The sublocation of each station: none for an empty row, else what
/// core::usgs::Sublocation::make accepts (bad_encoding with the station).
std::expected<Sublocations, Error> read_sublocations(
    const nc::File& file, const nc::DimInfo& station,
    const std::optional<nc::VarInfo>& var, const StopToken& stop) {
  if (not var) {
    return Sublocations(station.length);
  }
  auto rows = file.read_char_rows(var->name, stop);
  if (not rows) {
    return std::unexpected{std::move(rows).error()};
  }
  // One row per station: daily_vars checked `var` is over `station`.
  assert(rows->size() == station.length);
  using Sublocation = std::optional<core::usgs::Sublocation>;
  return core::traverse(
      std::views::iota(std::size_t{0}, rows->size()),
      [&](std::size_t i) -> std::expected<Sublocation, Error> {
        std::string text = trimmed(std::move((*rows)[i]));
        if (text.empty()) {
          return Sublocation{};
        }
        auto made = core::usgs::Sublocation::make(std::move(text));
        if (not made) {
          return fail(format_error(FormatErrc::bad_encoding,
                                   std::string{var->name.view()}, i));
        }
        return Sublocation{*std::move(made)};
      });
}

/// What a daily file adds (nothing for a file of instants): the file is 1.1
/// or later (SN 13), its statistic, its sublocations.
std::expected<std::optional<Daily>, Error> daily_of(
    const nc::File& file, const Structure& s, std::optional<DailyVars> vars,
    StationNcVersion version, const StopToken& stop) {
  if (not vars) {
    return std::optional<Daily>{};
  }
  if (version < StationNcVersion{.major = 1, .minor = 1}) {
    return fail(
        format_error(FormatErrc::bad_version,
                     std::format("{}.{}", version.major, version.minor)));
  }
  auto statistic = daily_statistic(file, s.data.front().var, version);
  if (not statistic) {
    return std::unexpected{std::move(statistic).error()};
  }
  auto rows = read_sublocations(file, s.station, vars->sublocation, stop);
  if (not rows) {
    return std::unexpected{std::move(rows).error()};
  }
  return std::optional<Daily>{Daily{.vars = *std::move(vars),
                                    .statistic = *statistic,
                                    .rows = *std::move(rows)}};
}

}  // namespace

std::expected<Read<Opened>, Error> open_v5(const nc::File& file,
                                           const StopToken& stop) {
  auto header = read_header(file);
  if (not header) {
    return std::unexpected{std::move(header).error()};
  }
  auto found = read_structure(file);
  if (not found) {
    return std::unexpected{std::move(found).error()};
  }
  const Structure& s = found->structure;
  auto parts = collect_read(
      [&] {
        return and_then_read(crs_of(file, s), [&](core::Epsg epsg) {
          return read_stations(file, s, epsg, stop);
        });
      },
      [&] { return read_schema(file, s.data); },
      [&] {
        return sample_counts(file, s, stop)
            .transform(pure<std::vector<std::size_t>>);
      });
  if (not parts) {
    return std::unexpected{std::move(parts).error()};
  }
  auto& [stations, schema, counts] = parts->value;
  auto daily = daily_of(file, s, std::move(found->daily), header->value, stop);
  if (not daily) {
    return std::unexpected{std::move(daily).error()};
  }
  const V5Origin origin{
      .version = header->value,
      .layout = s.timing.layout,
      .daily = *daily
                   ? std::optional{DailyBasis{.statistic = (*daily)->statistic}}
                   : std::nullopt};
  StationNcCatalog catalog{
      .origin = origin,
      .stations = catalog_stations(std::move(stations), counts),
      .schema = std::move(schema)};
  append(header->warnings, std::move(parts->warnings));
  return Read<Opened>{.value = {.structure = std::move(found->structure),
                                .catalog = std::move(catalog),
                                .daily = *std::move(daily)},
                      .warnings = std::move(header->warnings)};
}

}  // namespace mov::io::detail::station_nc
