// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/adcirc_netcdf.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "adcirc_run.hpp"
#include "model_netcdf.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/detail/adcirc_schema.hpp"
#include "mov/io/detail/station_groups.hpp"
#include "mov/io/detail/table_error.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/warning.hpp"

namespace mov::io {

namespace {

using detail::fail;
using detail::format_error;

// ---- the data variables of each kind
// ------------------------------------------

// One table: the names, and for each kind (in AdcircKind's order) which of
// them it reads. A vector's second component is the partner of its first.
constexpr std::array<nc::NcNameRef, 8> data_names{
    "zeta",  "u-vel", "v-vel", "pressure",
    "windx", "windy", "iceaf", "dynamicWaterlevelCorrection"};

struct Components {
  std::size_t first;
  std::size_t count;
};

constexpr std::array<Components, 6> components_of_kind{
    {{.first = 0, .count = 1},
     {.first = 1, .count = 2},
     {.first = 3, .count = 1},
     {.first = 4, .count = 2},
     {.first = 6, .count = 1},
     {.first = 7, .count = 1}}};

static_assert(static_cast<std::size_t>(AdcircKind::elevation) == 0 and
              static_cast<std::size_t>(AdcircKind::velocity) == 1 and
              static_cast<std::size_t>(AdcircKind::pressure) == 2 and
              static_cast<std::size_t>(AdcircKind::wind) == 3 and
              static_cast<std::size_t>(AdcircKind::ice) == 4 and
              static_cast<std::size_t>(AdcircKind::water_level_correction) ==
                  5);

constexpr std::array<AdcircKind, 6> kinds_in_search_order{
    AdcircKind::elevation, AdcircKind::velocity,
    AdcircKind::pressure,  AdcircKind::wind,
    AdcircKind::ice,       AdcircKind::water_level_correction};

std::span<const nc::NcNameRef> names_of(AdcircKind kind) {
  const Components c = components_of_kind[static_cast<std::size_t>(kind)];
  return std::span{data_names}.subspan(c.first, c.count);
}

// ---- the file's structure ---------------------------------------------------

struct Structure {
  nc::DimInfo time_dim;
  nc::DimInfo station_dim;
  nc::VarInfo time_var;
};

// Global attribute `model` is "ADCIRC" (LF 1.1: how v4 tells the file apart).
// An attribute that is no text is not that.
std::expected<void, Error> require_model(const nc::File& file) {
  auto model = detail::optional_text(file, nc::global, "model");
  if (not model) {
    return std::unexpected{std::move(model.error())};
  }
  const bool adcirc = *model and core::ascii::trim(**model) == "ADCIRC";
  if (not adcirc) {
    return fail(format_error(FormatErrc::not_this_format, "model"));
  }
  return {};
}

std::expected<Structure, Error> structure_of(const nc::File& file) {
  if (auto model = require_model(file); not model) {
    return std::unexpected{std::move(model.error())};
  }
  auto time_dim = detail::require_dim(file, "time");
  if (not time_dim) {
    return std::unexpected{std::move(time_dim.error())};
  }
  auto station_dim = detail::require_dim(file, "station");
  if (not station_dim) {
    return std::unexpected{std::move(station_dim.error())};
  }
  auto time_var = detail::require_var(file, "time");
  if (not time_var) {
    return std::unexpected{std::move(time_var.error())};
  }
  if (auto shape = detail::require_shape(*time_var, {time_dim->id});
      not shape) {
    return std::unexpected{std::move(shape.error())};
  }
  return Structure{.time_dim = *std::move(time_dim),
                   .station_dim = *std::move(station_dim),
                   .time_var = *std::move(time_var)};
}

std::expected<bool, Error> has_var(const nc::File& file, nc::NcNameRef name) {
  auto found = file.find_var(name);
  if (not found) {
    return fail(std::move(found.error()));
  }
  return found->has_value();
}

// The kind of the first variable, in that order, the file has. Whether a
// vector has its partner is data_variables' business; a lone v-vel or windy
// is another kind of file.
std::expected<AdcircKind, Error> detect_kind(const nc::File& file) {
  for (const AdcircKind kind : kinds_in_search_order) {
    const auto present = has_var(file, names_of(kind).front());
    if (not present) {
      return std::unexpected{present.error()};
    }
    if (*present) {
      return kind;
    }
  }
  for (const nc::NcNameRef lone : {data_names[2], data_names[5]}) {
    const auto present = has_var(file, lone);
    if (not present) {
      return std::unexpected{present.error()};
    }
    if (*present) {
      return fail(
          format_error(FormatErrc::not_this_format, std::string{lone.view()}));
    }
  }
  return fail(format_error(FormatErrc::missing_variable,
                           std::string{data_names.front().view()}));
}

// The data variables of `kind`, each over (time, station): the first missing
// is `missing_variable`, a later one the first's partner.
std::expected<std::vector<nc::VarInfo>, Error> data_variables(
    const nc::File& file, const Structure& structure, AdcircKind kind) {
  std::vector<nc::VarInfo> vars;
  for (const nc::NcNameRef name : names_of(kind)) {
    auto var = detail::require_var(file, name);
    const auto* missing =
        var ? nullptr : std::get_if<FormatError>(&var.error());
    if (missing != nullptr and missing->code == FormatErrc::missing_variable and
        not vars.empty()) {
      return fail(format_error(FormatErrc::partner_variable_missing,
                               std::string{name.view()}));
    }
    if (not var) {
      return std::unexpected{std::move(var.error())};
    }
    if (auto shape = detail::require_shape(
            *var, {structure.time_dim.id, structure.station_dim.id});
        not shape) {
      return std::unexpected{std::move(shape.error())};
    }
    vars.push_back(*std::move(var));
  }
  return vars;
}

std::expected<bool, Error> has_names(const nc::File& file) {
  return has_var(file, "station_name");
}

detail::StationVariables station_variables(const nc::DimInfo& dim, bool names) {
  return {
      .dim = dim,
      .x = nc::literal("x"),
      .y = nc::literal("y"),
      .names = names ? std::optional<nc::NcNameRef>{nc::literal("station_name")}
                     : std::nullopt,
      .time_dim = std::nullopt,
      .source = core::DataSource::adcirc};
}

// ---- the coordinates of the stations
// ---------------------

// A `crs_mismatch` warning when the coordinates of the run and the kind of
// `crs` disagree: the positions, and the direction of the vectors, would be
// wrong.
std::vector<Warning> crs_warnings(const detail::AdcircRun& run, core::Epsg crs,
                                  CrsKind grid) {
  using detail::AdcircCoordinates;
  const auto says = run.coordinates();
  const bool geographic = grid == CrsKind::geographic;
  if (not says or (*says == AdcircCoordinates::spherical) == geographic) {
    return {};
  }
  return std::vector<Warning>{
      {.code = WarningCode::crs_mismatch,
       .subject =
           std::format("ics {} but EPSG:{} is {}", run.ics.value_or(0),
                       crs.code(), geographic ? "geographic" : "projected"),
       .count = 1}};
}

// The variables of the stations with the longitudes (eastings) as x, whichever
// variable holds them: as the caller says, or else as detail::station_axes
// finds, with a warning when that is not `x` or not certain. Only longitudes
// and latitudes can be told apart.
std::expected<Read<detail::StationVariables>, Error> oriented_variables(
    const nc::File& file, const nc::DimInfo& dim, const detail::AdcircRun& run,
    CrsKind grid, AxisOrder axes, const StopToken& stop) {
  const auto names = has_names(file);
  if (not names) {
    return std::unexpected{names.error()};
  }
  Read<detail::StationVariables> out{.value = station_variables(dim, *names),
                                     .warnings = {}};
  if (axes == AxisOrder::exchanged) {
    std::swap(out.value.x, out.value.y);
  }
  if (axes != AxisOrder::automatic or grid != CrsKind::geographic) {
    return out;
  }
  const auto x = detail::coordinate_values(file, out.value, out.value.x, stop);
  if (not x) {
    return std::unexpected{x.error()};
  }
  const auto y = detail::coordinate_values(file, out.value, out.value.y, stop);
  if (not y) {
    return std::unexpected{y.error()};
  }
  const detail::StationAxes found = detail::station_axes(run, *x, *y);
  if (detail::are_exchanged(found)) {
    std::swap(out.value.x, out.value.y);
  }
  if (auto warning = detail::axes_warning(found, dim.length)) {
    out.warnings.push_back(*std::move(warning));
  }
  return out;
}

// ---- the clock
// ----------------------------------------------------------------

// ADCIRC writes the whole line of its fort.15 after "seconds since", with the
// comment that may follow the date there and starts with an exclamation mark.
std::string_view without_comment(std::string_view units) {
  return core::ascii::trim(units.substr(0, units.find('!')));
}

// The time unit of the file as text, and what it says if it is a CF time unit.
struct UnitsOfTime {
  std::optional<std::string> text;
  std::optional<Read<CfTimeUnits>> parsed;
};

UnitsOfTime units_of(std::optional<std::string> text) {
  UnitsOfTime out{.text = std::move(text), .parsed = std::nullopt};
  if (out.text) {
    if (auto parsed = parse_cf_time_units(without_comment(*out.text))) {
      out.parsed = *std::move(parsed);
    }
  }
  return out;
}

// Whether `units` is `line` as ADCIRC cuts it (netcdfio.F90, date_string*60).
bool is_cut(const UnitsOfTime& units, std::string_view line) {
  constexpr std::size_t kept = 60;
  return line.size() > kept and core::ascii::trim(units.text.value_or("")) ==
                                    core::ascii::trim(line.substr(0, kept));
}

// Whether `units` has no date and counts in something else than ADCIRC's
// seconds, as another program can leave it: "hours since the start". With a
// start given, its numbers would be taken for seconds.
bool counts_otherwise(const UnitsOfTime& units) {
  if (units.parsed or not units.text) {
    return false;
  }
  std::string_view rest = *units.text;
  const auto unit = detail::next_word(rest).and_then(parse_cf_time_unit);
  return unit and *unit != CfTimeUnit::second;
}

// What `time:units` says, or the line it was made of. ADCIRC writes "seconds
// since " and the date of its fort.15 to `units`, cut at 60 characters, which
// can lose a time zone, and the whole date to `base_date`. `base_date` counts
// when it has a date and `units` is what the cut left of it, or has none. Any
// other `units` was changed after the run (every other program reads that
// attribute) and stands.
std::expected<UnitsOfTime, Error> read_units(const nc::File& file,
                                             const nc::VarInfo& time) {
  auto text = detail::optional_text(file, time.name, "units");
  if (not text) {
    return std::unexpected{std::move(text.error())};
  }
  const auto date = detail::optional_text(file, time.name, "base_date");
  if (not date) {
    return std::unexpected{date.error()};
  }
  UnitsOfTime units = units_of(*std::move(text));
  if (*date) {
    const std::string line =
        std::format("seconds since {}", core::ascii::trim(**date));
    UnitsOfTime whole = units_of(line);
    if (whole.parsed and (not units.parsed or is_cut(units, line))) {
      units = std::move(whole);
    }
  }
  if (units.text and counts_otherwise(units)) {
    return fail(
        ParseError::make(ParseErrc::bad_time_units, {.line = 1}, *units.text));
  }
  return units;
}

// `units` as a caller is told of it; none without a text.
std::optional<TimeUnitsAttr> units_attr(const UnitsOfTime& units) {
  return units.text.transform([&units](const std::string& text) {
    return TimeUnitsAttr{
        .text = text,
        .parsed = units.parsed.transform(
            [](const Read<CfTimeUnits>& read) { return read.value; })};
  });
}

// ADCIRC counts seconds from its cold start. A given one wins; the epoch of
// `units` is then only checked against it.
std::expected<Read<CfClock>, Error> clock_from_cold_start(
    const Structure& structure, const UnitsOfTime& units, core::Time given) {
  auto clock = detail::make_clock({.unit = CfTimeUnit::second, .epoch = given},
                                  CfCalendar::proleptic_gregorian,
                                  structure.time_var.name.view());
  if (not clock) {
    return std::unexpected{std::move(clock.error())};
  }
  Read<CfClock> out{.value = *clock, .warnings = {}};
  if (units.text and units.parsed and
      std::chrono::abs(units.parsed->value.epoch - given) >
          std::chrono::seconds{1}) {
    out.warnings.push_back({.code = WarningCode::cold_start_differs,
                            .subject = *units.text,
                            .count = 1});
  }
  return out;
}

// No cold start: the clock of `units`, which must then be a CF time unit and
// not the placeholder NCDATE leaves; the epoch it gives is said.
std::expected<Read<CfClock>, Error> clock_from_units(const nc::File& file,
                                                     const Structure& structure,
                                                     const UnitsOfTime& units) {
  if (not units.text) {
    return fail(
        format_error(FormatErrc::cold_start_required,
                     std::string{structure.time_var.name.view()} + ":units"));
  }
  if (not units.parsed) {
    return fail(format_error(FormatErrc::cold_start_required, *units.text));
  }
  const auto calendar = detail::read_calendar(file, structure.time_var);
  if (not calendar) {
    return std::unexpected{calendar.error()};
  }
  return detail::make_clock(units.parsed->value, *calendar,
                            structure.time_var.name.view())
      .transform([&](const CfClock& clock) {
        Read<CfClock> out{.value = clock, .warnings = units.parsed->warnings};
        out.warnings.push_back({.code = WarningCode::epoch_used,
                                .subject = *units.text,
                                .count = 1});
        return out;
      });
}

std::expected<Read<CfClock>, Error> clock_of(
    const nc::File& file, const Structure& structure,
    const std::optional<core::Time>& given) {
  auto units = read_units(file, structure.time_var);
  if (not units) {
    return std::unexpected{std::move(units.error())};
  }
  if (given) {
    return clock_from_cold_start(structure, *units, *given);
  }
  return clock_from_units(file, structure, *units);
}

// ---- classifying values
// -------------------------------------------------------

// One raw value, classified. `fill` marks a value the model or the file says
// is no data (as opposed to NaN): in a vector it takes the partner with it.
struct Cell {
  core::Sample sample{};
  bool fill{false};
};

template <nc::Numeric T>
double unpacked(const nc::Masking<T>& mask, T raw) {
  const double wide = nc::detail::widen(raw);
  const double scaled = mask.scale ? wide * *mask.scale : wide;
  return mask.offset ? scaled + *mask.offset : scaled;
}

// Elevation at or below -999 is Dry (ADCIRC's fill is -99999), whatever
// the _FillValue attribute says; for every other output it is fill, so
// Missing. Anything else the attributes mask is Missing; NaN and infinities
// too, but they are counted.
template <nc::Numeric T>
Cell classify(AdcircKind kind, const nc::Masking<T>& mask, T raw,
              std::size_t& nonfinite) {
  const double physical = unpacked(mask, raw);
  if (not std::isfinite(physical)) {
    ++nonfinite;
    return {.sample = core::Missing{}, .fill = false};
  }
  if (core::is_dry(physical)) {
    return kind == AdcircKind::elevation
               ? Cell{.sample = core::Dry{}, .fill = false}
               : Cell{.sample = core::Missing{}, .fill = true};
  }
  if (mask.masks(raw)) {
    return {.sample = core::Missing{}, .fill = true};
  }
  return {.sample = mask.apply(raw), .fill = false};
}

// ---- reading the data variables
// -------------------------------------------------

// The columns of one data variable for the selected stations, and which of
// their cells were fill (flat, [position * times + time];
// combine_partner_fill needs it).
struct Gathered {
  std::vector<core::Column> columns;  // [selected position]
  std::vector<bool> fill;
  std::size_t nonfinite{0};
};

// What the data variables of a read have in common.
struct ValueSource {
  const nc::File& file;
  AdcircKind kind;
  std::size_t times;
  int station_dim;
  std::span<const std::size_t> selection;
  std::optional<detail::GroupingPolicy> policy;
  const StopToken& stop;
};

std::expected<Gathered, Error> read_component(const ValueSource& source,
                                              const nc::VarInfo& var) {
  const std::size_t selected = source.selection.size();
  Gathered out{.columns = detail::empty_columns(selected, source.times),
               .fill = std::vector<bool>(selected * source.times, false),
               .nonfinite = 0};
  // Nearby stations share a read, as far as the file's chunks make that cheap.
  const auto groups = detail::plan_groups(source.file, var, source.station_dim,
                                          source.selection, source.policy);
  if (not groups) {
    return std::unexpected{groups.error()};
  }
  const detail::GatherPlan plan{.variable = var.name,
                                .times = source.times,
                                .layer = std::nullopt,
                                .groups = *groups};
  const auto run = [&]<nc::Numeric T>() -> std::expected<void, Error> {
    const auto mask = source.file.masking<T>(var.name);
    if (not mask) {
      return fail(mask.error());
    }
    return detail::gather<T>(
        source.file, plan, source.stop,
        [&](std::size_t position, std::size_t t, T raw) {
          const Cell cell = classify(source.kind, *mask, raw, out.nonfinite);
          out.columns[position][t] = cell.sample;
          out.fill[(position * source.times) + t] = cell.fill;
        });
  };
  if (auto done = detail::dispatch_model_numeric(source.file, var, run);
      not done) {
    return std::unexpected{std::move(done.error())};
  }
  return out;
}

// A fill in either component of a vector makes both Missing (v4 tested the
// first component only). (A NaN is not fill: it empties its own component
// only, and the magnitude is Missing either way.)
void combine_partner_fill(Gathered& first, Gathered& second) {
  for (auto&& [a, b, a_fill, b_fill] : std::views::zip(
           first.columns | std::views::join, second.columns | std::views::join,
           first.fill, second.fill)) {
    if (a_fill or b_fill) {
      a = core::Missing{};
      b = core::Missing{};
    }
  }
}

// The columns of every data variable, and what was not finite in them.
struct Values {
  std::vector<core::Variable> variables;
  std::size_t nonfinite{0};
  std::string nonfinite_in;  // the first variable that had one
};

std::expected<Values, Error> read_values(const ValueSource source,
                                         std::span<const nc::VarInfo> vars,
                                         std::vector<core::SeriesMeta> schema) {
  std::vector<Gathered> parts;
  parts.reserve(vars.size());
  Values out;
  for (const nc::VarInfo& var : vars) {
    auto gathered = read_component(source, var);
    if (not gathered) {
      return std::unexpected{std::move(gathered.error())};
    }
    if (gathered->nonfinite > 0 and out.nonfinite == 0) {
      out.nonfinite_in = std::string{var.name.view()};
    }
    out.nonfinite += gathered->nonfinite;
    parts.push_back(*std::move(gathered));
  }
  if (parts.size() == 2) {
    combine_partner_fill(parts[0], parts[1]);
  }
  out.variables = detail::variables_of(
      std::move(schema),
      core::to_vector(parts | std::views::transform([](Gathered& g) {
                        return std::move(g.columns);
                      })));
  return out;
}

// What a read finds out before it reads values: the file's structure and the
// data variables of the kind asked for.
struct Setup {
  Structure structure;
  std::vector<nc::VarInfo> vars;
};

std::expected<Setup, Error> set_up(const nc::File& file,
                                   const AdcircNcRequest& request) {
  auto structure = structure_of(file);
  if (not structure) {
    return std::unexpected{std::move(structure.error())};
  }
  if (auto ok = detail::require_selection(request.stations,
                                          structure->station_dim.length);
      not ok) {
    return std::unexpected{std::move(ok.error())};
  }
  auto vars = data_variables(file, *structure, request.kind);
  if (not vars) {
    return std::unexpected{std::move(vars.error())};
  }
  if (auto size = detail::check_result_size(
          file, vars->front().name.view(), request.stations.indices().size(),
          structure->time_dim.length, vars->size());
      not size) {
    return std::unexpected{std::move(size.error())};
  }
  return Setup{.structure = *std::move(structure), .vars = *std::move(vars)};
}

// ---- outline
// ---------------------------------------------------------------------

// The value of `time` at `index`, after the start of the run; nullopt for one
// that is no time.
std::expected<std::optional<std::chrono::milliseconds>, Error> step_at(
    const nc::File& file, const nc::VarInfo& time, CfTimeUnit unit,
    std::size_t index, const StopToken& stop) {
  return file
      .read<double>(time.name, {nc::DimRange{.start = index, .count = 1}}, stop)
      .transform([unit](const std::vector<double>& value) {
        return core::checked_time(value.front(),
                                  std::chrono::milliseconds{unit_ms(unit)},
                                  core::Time{})
            .transform(&core::Time::time_since_epoch);
      });
}

std::expected<AdcircSteps, Error> steps_of(const nc::File& file,
                                           const Structure& structure,
                                           CfTimeUnit unit,
                                           const StopToken& stop) {
  AdcircSteps steps{.count = structure.time_dim.length};
  if (steps.count == 0) {
    return steps;
  }
  const auto first = step_at(file, structure.time_var, unit, 0, stop);
  if (not first) {
    return std::unexpected{first.error()};
  }
  const auto last =
      step_at(file, structure.time_var, unit, steps.count - 1, stop);
  if (not last) {
    return std::unexpected{last.error()};
  }
  steps.first = *first;
  steps.last = *last;
  return steps;
}

// Whether the clock of the file can be read: its calendar, and with a date of
// its own that too.
std::expected<void, Error> check_calendar(const nc::File& file,
                                          const Structure& structure,
                                          const UnitsOfTime& units) {
  return detail::read_calendar(file, structure.time_var)
      .and_then([&](CfCalendar calendar) -> std::expected<void, Error> {
        if (not units.parsed) {
          return {};
        }
        return detail::make_clock(units.parsed->value, calendar,
                                  structure.time_var.name.view())
            .transform([](const CfClock&) {});
      });
}

std::expected<AdcircNcOutline, Error> outline_file(const nc::File& file,
                                                   const StopToken& stop) {
  const auto structure = structure_of(file);
  if (not structure) {
    return std::unexpected{structure.error()};
  }
  const auto kind = detect_kind(file);
  if (not kind) {
    return std::unexpected{kind.error()};
  }
  const auto vars = data_variables(file, *structure, *kind);
  if (not vars) {
    return std::unexpected{vars.error()};
  }
  // What no answer of the user can mend is said before the user is asked.
  if (const auto size = detail::check_result_size(
          file, vars->front().name.view(), structure->station_dim.length,
          std::max<std::size_t>(structure->time_dim.length, 1), vars->size());
      not size) {
    return std::unexpected{size.error()};
  }
  const auto units = read_units(file, structure->time_var);
  if (not units) {
    return std::unexpected{units.error()};
  }
  if (const auto calendar = check_calendar(file, *structure, *units);
      not calendar) {
    return std::unexpected{calendar.error()};
  }
  const auto steps = steps_of(
      file, *structure,
      units->parsed ? units->parsed->value.unit : CfTimeUnit::second, stop);
  if (not steps) {
    return std::unexpected{steps.error()};
  }
  const detail::StationVariables stations =
      station_variables(structure->station_dim, false);
  const auto x = detail::coordinate_values(file, stations, stations.x, stop);
  if (not x) {
    return std::unexpected{x.error()};
  }
  const auto y = detail::coordinate_values(file, stations, stations.y, stop);
  if (not y) {
    return std::unexpected{y.error()};
  }
  const auto is_latitude = [](double value) { return std::abs(value) <= 90.0; };
  return AdcircNcOutline{
      .kind = *kind,
      .stations = structure->station_dim.length,
      .steps = *steps,
      .time_units = units_attr(*units),
      .first = x->empty()
                   ? std::nullopt
                   : std::optional{core::Xy{.x = x->front(), .y = y->front()}},
      .either_order = std::ranges::all_of(*x, is_latitude) and
                      std::ranges::all_of(*y, is_latitude)};
}

// ---- inspect
// ---------------------------------------------------------------------

std::expected<Read<AdcircNcCatalog>, Error> inspect_file(
    const nc::File& file, const AdcircNcInspectRequest& request,
    const StopToken& stop) {
  const core::Epsg crs = request.crs;
  auto structure = structure_of(file);
  if (not structure) {
    return std::unexpected{std::move(structure.error())};
  }
  auto kind = detect_kind(file);
  if (not kind) {
    return std::unexpected{std::move(kind.error())};
  }
  if (auto vars = data_variables(file, *structure, *kind); not vars) {
    return std::unexpected{std::move(vars.error())};
  }
  if (auto size = detail::check_station_count(file, structure->station_dim);
      not size) {
    return std::unexpected{std::move(size.error())};
  }
  const auto grid = crs_kind(crs);
  if (not grid) {
    return fail(detail::to_format_error(grid.error(), std::nullopt));
  }
  const auto run = detail::read_adcirc_run(file);
  if (not run) {
    return std::unexpected{run.error()};
  }
  auto variables = oriented_variables(file, structure->station_dim, *run, *grid,
                                      request.axes, stop);
  if (not variables) {
    return std::unexpected{std::move(variables.error())};
  }
  const core::StationSelection all =
      core::StationSelection::all(structure->station_dim.length);
  auto stations =
      detail::read_stations(file, variables->value, crs, all.indices(), stop);
  if (not stations) {
    return std::unexpected{std::move(stations.error())};
  }
  auto units = read_units(file, structure->time_var);
  if (not units) {
    return std::unexpected{std::move(units.error())};
  }
  AdcircNcCatalog catalog{.kind = *kind,
                          .stations = std::move(stations->value),
                          .times = structure->time_dim.length,
                          .time_units = std::nullopt};
  std::vector<Warning> warnings = std::move(stations->warnings);
  append(warnings, std::move(variables->warnings));
  append(warnings, crs_warnings(*run, crs, *grid));
  catalog.time_units = units_attr(*units);
  if (units->parsed) {
    append(warnings, std::move(units->parsed->warnings));
  }
  return Read<AdcircNcCatalog>{.value = std::move(catalog),
                               .warnings = std::move(warnings)};
}

// ---- read
// ------------------------------------------------------------------------

std::expected<Read<core::StationTable>, Error> read_file(
    const nc::File& file, const AdcircNcRequest& request,
    const std::optional<detail::GroupingPolicy>& policy,
    const StopToken& stop) {
  auto setup = set_up(file, request);
  if (not setup) {
    return std::unexpected{std::move(setup.error())};
  }
  const Structure& structure = setup->structure;
  const auto grid = crs_kind(request.crs);
  if (not grid) {
    return fail(detail::to_format_error(grid.error(), std::nullopt));
  }
  auto clock = clock_of(file, structure, request.cold_start);
  if (not clock) {
    return std::unexpected{std::move(clock.error())};
  }
  auto axis =
      detail::read_time_axis(file, structure.time_var, clock->value, stop);
  if (not axis) {
    return std::unexpected{std::move(axis.error())};
  }
  const auto run = detail::read_adcirc_run(file);
  if (not run) {
    return std::unexpected{run.error()};
  }
  auto variables = oriented_variables(file, structure.station_dim, *run, *grid,
                                      request.axes, stop);
  if (not variables) {
    return std::unexpected{std::move(variables.error())};
  }
  const std::span<const std::size_t> selection = request.stations.indices();
  auto stations = detail::read_stations(file, variables->value, request.crs,
                                        selection, stop);
  if (not stations) {
    return std::unexpected{std::move(stations.error())};
  }
  const auto units =
      detail::optional_text(file, setup->vars.front().name, "units");
  if (not units) {
    return std::unexpected{units.error()};
  }
  auto columns = detail::adcirc_columns(*run, request.kind, *units);
  auto values = read_values(
      {.file = file,
       .kind = request.kind,
       .times = structure.time_dim.length,
       .station_dim = structure.station_dim.id,
       .selection = selection,
       .policy = policy,
       .stop = stop},
      setup->vars, detail::adcirc_schema(request.kind, *grid, columns.value));
  if (not values) {
    return std::unexpected{std::move(values.error())};
  }
  std::vector<Warning> warnings = crs_warnings(*run, request.crs, *grid);
  append(warnings, std::move(variables->warnings));
  append(warnings, std::move(columns.warnings));
  append(warnings, std::move(clock->warnings));
  append_if_counted(warnings, {.code = WarningCode::nonfinite_masked,
                               .subject = std::move(values->nonfinite_in),
                               .count = values->nonfinite});
  return detail::assemble_table(std::move(values->variables), *std::move(axis),
                                *std::move(stations), std::move(warnings));
}

}  // namespace

std::vector<std::string> adcirc_variables(AdcircKind kind) {
  return core::to_vector(names_of(kind) |
                         std::views::transform([](nc::NcNameRef name) {
                           return std::string{name.view()};
                         }));
}

std::expected<AdcircNcOutline, Error> outline_adcirc_netcdf(
    const std::filesystem::path& path, const ReadContext& ctx) {
  return detail::with_file(path, ctx.limits, [&](const nc::File& file) {
    return outline_file(file, ctx.stop);
  });
}

std::expected<Read<AdcircNcCatalog>, Error> inspect_adcirc_netcdf(
    const std::filesystem::path& path, const AdcircNcInspectRequest& request,
    const ReadContext& ctx) {
  return detail::with_file(path, ctx.limits, [&](const nc::File& file) {
    return inspect_file(file, request, ctx.stop);
  });
}

namespace detail {

std::expected<Read<core::StationTable>, Error> read_adcirc_netcdf(
    const std::filesystem::path& path, const AdcircNcRequest& request,
    const ReadContext& ctx, std::optional<GroupingPolicy> policy) {
  return with_file(path, ctx.limits, [&](const nc::File& file) {
    return read_file(file, request, policy, ctx.stop);
  });
}

}  // namespace detail

std::expected<Read<core::StationTable>, Error> read_adcirc_netcdf(
    const std::filesystem::path& path, const AdcircNcRequest& request,
    const ReadContext& ctx) {
  return detail::read_adcirc_netcdf(path, request, ctx, std::nullopt);
}

}  // namespace mov::io
