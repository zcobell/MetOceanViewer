// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/legacy_session.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "model_netcdf.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/utf8.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/station_names.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/warning.hpp"

namespace mov::io {

namespace {

// ---- the variables ---------------------------------------------------------

// A variable of the file, one element per row (or one, of the chart); nullopt
// when the file has none, or one that is not v4's.
using Texts = std::optional<std::vector<std::string>>;
using Numbers = std::optional<std::vector<core::Sample>>;

constexpr nc::NcNameRef row_dimension = nc::literal("ntimeseries");
constexpr nc::NcNameRef file_variable = nc::literal("timeseries_filename");

bool is_number(nc::Type type) {
  constexpr std::array types{nc::Type::byte, nc::Type::short_, nc::Type::int_,
                             nc::Type::float_, nc::Type::double_};
  return std::ranges::contains(types, type);
}

bool is_text(nc::Type type) { return type == nc::Type::string; }

// The optional variables of an open session, read one after the other. The
// first error stops the reading: after it every variable is absent, and the
// caller asks for it once, at the end.
class Variables {
 public:
  // `file` and `stop` outlive it.
  Variables(const nc::File& file, const nc::DimInfo& rows,
            const StopToken& stop) noexcept
      : file_{&file}, stop_{&stop}, row_dim_{rows.id} {}

  [[nodiscard]] Texts row_texts(nc::NcNameRef name) {
    return over_rows(name, is_text) ? texts(name) : std::nullopt;
  }
  [[nodiscard]] Numbers row_numbers(nc::NcNameRef name) {
    return over_rows(name, is_number) ? numbers(name) : std::nullopt;
  }
  [[nodiscard]] Texts one_text(nc::NcNameRef name) {
    return single(name, is_text) ? texts(name) : std::nullopt;
  }
  [[nodiscard]] Numbers one_number(nc::NcNameRef name) {
    return single(name, is_number) ? numbers(name) : std::nullopt;
  }

  // Whether the file has `name` as a text: v4 wrote the kind in both ways.
  [[nodiscard]] bool has_text(nc::NcNameRef name) {
    const auto var = find(name);
    return var and is_text(var->type);
  }

  [[nodiscard]] std::expected<std::vector<Warning>, Error> finish() && {
    if (error_) {
      return std::unexpected{*std::move(error_)};
    }
    return std::move(warnings_);
  }

 private:
  template <class T>
  std::optional<T> keep(std::expected<T, Error> result) {
    if (not result) {
      error_ = std::move(result).error();
      return std::nullopt;
    }
    return *std::move(result);
  }

  std::optional<nc::VarInfo> find(nc::NcNameRef name) {
    if (error_) {
      return std::nullopt;
    }
    auto found = file_->find_var(name);
    if (not found) {
      error_ = std::move(found).error();
      return std::nullopt;
    }
    return *std::move(found);
  }

  bool over_rows(nc::NcNameRef name, bool (*is_type)(nc::Type)) {
    return usable(name, is_type, [&](const std::vector<nc::DimInfo>& dims) {
      return dims.size() == 1 and dims.front().id == row_dim_;
    });
  }
  bool single(nc::NcNameRef name, bool (*is_type)(nc::Type)) {
    return usable(name, is_type, [](const std::vector<nc::DimInfo>& dims) {
      return std::ranges::all_of(
          dims, [](std::size_t length) { return length == 1; },
          &nc::DimInfo::length);
    });
  }
  template <class Fits>
  bool usable(nc::NcNameRef name, bool (*is_type)(nc::Type), Fits fits) {
    const auto var = find(name);
    if (not var) {
      return false;
    }
    const bool ok = is_type(var->type) and fits(var->dims);
    if (not ok) {
      warnings_.push_back({.code = WarningCode::skipped_variable,
                           .subject = std::string{name.view()}});
    }
    return ok;
  }

  Texts texts(nc::NcNameRef name) {
    return keep(file_->read_strings(name, *stop_));
  }
  Numbers numbers(nc::NcNameRef name) {
    const auto var = find(name);
    return var ? keep(file_->read_samples(name, nc::whole(*var), *stop_))
               : std::nullopt;
  }

  const nc::File* file_;
  const StopToken* stop_;
  int row_dim_;
  std::vector<Warning> warnings_;
  std::optional<Error> error_;
};

// ---- values ----------------------------------------------------------------

// `text` as UTF-8 of at most ParseError::max_context_bytes, for a message.
std::string shown_text(std::string_view text) {
  const auto cleaned = detail::replace_invalid_utf8(
      detail::truncate_utf8(text, ParseError::max_context_bytes));
  return detail::subject_of(cleaned.text.view());
}

// Collects what cannot be used while a row, or the chart, is put together.
class Settings {
 public:
  explicit Settings(std::size_t row) noexcept : row_{row} {}

  // What `parse` (double -> optional<T>) makes of this row's number;
  // `fallback` without the variable, and, reported, when it makes nothing.
  template <class T, class Parse>
  [[nodiscard]] T number(LegacySetting setting, const Numbers& column,
                         T fallback, Parse parse) {
    if (not column) {
      return fallback;
    }
    const std::optional<double> value = column->at(row_).value();
    if (std::optional<T> parsed = value.and_then(parse)) {
      return *std::move(parsed);
    }
    report(setting, value ? std::format("{}", *value) : std::string{});
    return fallback;
  }

  // The same for a text (`parse`: string_view -> optional<T>). An empty one
  // says nothing.
  template <class T, class Parse>
  [[nodiscard]] std::optional<T> text(LegacySetting setting,
                                      const Texts& column, Parse parse) {
    if (not column or column->at(row_).empty()) {
      return std::nullopt;
    }
    const std::string& value = column->at(row_);
    std::optional<T> parsed = value.size() <= max_legacy_text_bytes
                                  ? parse(std::string_view{value})
                                  : std::nullopt;
    if (not parsed) {
      report(setting, value);
    }
    return parsed;
  }

  void report(LegacySetting setting, std::string_view found) {
    unusable_.push_back({.setting = setting, .found = shown_text(found)});
  }

  [[nodiscard]] std::vector<UnusableSetting> take() && {
    return std::move(unusable_);
  }

 private:
  std::size_t row_;
  std::vector<UnusableSetting> unusable_;
};

std::optional<int> whole_number(double value) {
  constexpr double limit = std::numeric_limits<int>::max();
  if (std::trunc(value) != value or std::abs(value) > limit) {
    return std::nullopt;
  }
  return static_cast<int>(value);
}

std::optional<double> any_number(double value) { return value; }

// A name or label: bytes that are not UTF-8 are mended, and counted.
class Mended {
 public:
  explicit Mended(nc::NcNameRef variable) noexcept : variable_{variable} {}

  [[nodiscard]] std::string operator()(std::string_view text) {
    const auto cleaned = detail::replace_invalid_utf8(text);
    count_ += cleaned.replaced ? 1U : 0U;
    return std::string{cleaned.text.view()};
  }
  void warn(std::vector<Warning>& warnings) const {
    append_if_counted(warnings, {.code = WarningCode::invalid_utf8_replaced,
                                 .subject = std::string{variable_.view()},
                                 .count = count_});
  }

 private:
  nc::NcNameRef variable_;
  std::size_t count_{0};
};

// "#rrggbb", as QColor::name() wrote it.
std::optional<LegacyColor> parse_color(std::string_view text) {
  if (text.size() != 7 or text.front() != '#') {
    return std::nullopt;
  }
  const auto part = [text](std::size_t at) -> std::optional<std::uint8_t> {
    const std::string_view digits = text.substr(at, 2);
    unsigned value = 0;
    const char* const end = digits.data() + digits.size();
    const auto [stopped, ec] = std::from_chars(digits.data(), end, value, 16);
    return ec == std::errc{} and stopped == end
               ? std::optional{static_cast<std::uint8_t>(value)}
               : std::nullopt;
  };
  const auto red = part(1);
  const auto green = part(3);
  const auto blue = part(5);
  if (not red or not green or not blue) {
    return std::nullopt;
  }
  return LegacyColor{.red = *red, .green = *green, .blue = *blue};
}

std::optional<core::Time> parse_time(std::string_view text) {
  const auto time = core::parse_utc_datetime(text);
  return time ? std::optional{*time} : std::nullopt;
}

// v4's hours as milliseconds.
std::optional<std::chrono::milliseconds> parse_shift(double hours) {
  constexpr double ms_per_hour = 3.6e6;
  const double ms = std::round(hours * ms_per_hour);
  if (not(std::abs(ms) <= static_cast<double>(core::max_abs_time_ms))) {
    return std::nullopt;
  }
  return std::chrono::milliseconds{static_cast<std::int64_t>(ms)};
}

std::optional<core::Epsg> parse_crs(double value) {
  return whole_number(value).and_then([](int code) {
    const auto crs = core::Epsg::make(code);
    return crs ? std::optional{*crs} : std::nullopt;
  });
}

std::optional<LegacyLineStyle> parse_line_style(double value) {
  constexpr std::array styles{LegacyLineStyle::none, LegacyLineStyle::solid,
                              LegacyLineStyle::dash, LegacyLineStyle::dash_dot,
                              LegacyLineStyle::dash_dot_dot};
  const auto number = whole_number(value);
  if (not number or *number < 0 or
      std::cmp_greater_equal(*number, styles.size())) {
    return std::nullopt;
  }
  return styles.at(static_cast<std::size_t>(*number));
}

// ---- the kind of file ------------------------------------------------------

// The numbers v4 gave its kinds (docs/legacy-formats.md 10.5): 3.0.0 and
// 3.0.1; 3.0.2, which did not know its own station netCDF yet; and every
// version since. A number none of them has was their "error".
std::optional<LegacyKindHint> kind_of_number(int number, bool maybe_3_0_2) {
  using enum LegacyFileKind;
  const auto then = [maybe_3_0_2](LegacyFileKind kind) {
    return maybe_3_0_2 ? std::optional{kind} : std::nullopt;
  };
  switch (number) {
    case -99990:
    case 0:
      return LegacyKindHint{.kind = adcirc_netcdf};
    case -99991:
    case 1:
      return LegacyKindHint{.kind = dflow_netcdf};
    case -99992:
      return LegacyKindHint{.kind = adcirc_ascii};
    case -99993:
    case 4:
      return LegacyKindHint{.kind = imeds};
    case 2:
      return LegacyKindHint{.kind = station_netcdf,
                            .in_3_0_2 = then(adcirc_ascii)};
    case 3:
      return LegacyKindHint{.kind = adcirc_ascii, .in_3_0_2 = then(imeds)};
    default:
      return std::nullopt;
  }
}

// The names before the numbers: those of version 2, and those of the
// development of version 3, which for a week wrote the number as text.
std::optional<LegacyKindHint> kind_of_word(std::string_view word) {
  using enum LegacyFileKind;
  struct Word {
    std::string_view word;
    LegacyFileKind kind;
  };
  constexpr std::array words{
      Word{.word = "IMEDS", .kind = imeds},
      Word{.word = "NETCDF", .kind = adcirc_netcdf},
      Word{.word = "ADCIRC", .kind = adcirc_ascii},
      Word{.word = "NETCDF-ADCIRC", .kind = adcirc_netcdf},
      Word{.word = "NETCDF-DFLOW", .kind = dflow_netcdf},
      Word{.word = "ASCII-ADCIRC", .kind = adcirc_ascii},
      Word{.word = "ASCII-IMEDS", .kind = imeds},
  };
  const auto* const known = std::ranges::find_if(words, [word](const Word& w) {
    return core::ascii::equal_ignore_case(w.word, word);
  });
  if (known != words.end()) {
    return LegacyKindHint{.kind = known->kind};
  }
  const auto number = detail::parse_int<int>(word);
  return number ? kind_of_number(*number, false) : std::nullopt;
}

// ---- the rows --------------------------------------------------------------

struct RowColumns {
  std::vector<std::string> files;
  Texts names;
  Texts colors;
  Texts kind_words;
  Numbers kind_numbers;
  Texts cold_starts;
  Texts station_files;
  Numbers crs;
  Numbers multipliers;
  Numbers y_shifts;
  Numbers x_shifts;
  Numbers shown;
  Texts dflow_variables;
  Numbers layers;
  Numbers line_styles;
};

RowColumns read_columns(Variables& in, std::vector<std::string> files) {
  constexpr nc::NcNameRef kind = nc::literal("timeseries_filetype");
  const bool words = in.has_text(kind);
  return {
      .files = std::move(files),
      .names = in.row_texts("timeseries_names"),
      .colors = in.row_texts("timeseries_colors"),
      .kind_words = words ? in.row_texts(kind) : std::nullopt,
      .kind_numbers = words ? std::nullopt : in.row_numbers(kind),
      .cold_starts = in.row_texts("timeseries_coldstartdate"),
      .station_files = in.row_texts("timeseries_stationfile"),
      .crs = in.row_numbers("timeseries_epsg"),
      .multipliers = in.row_numbers("timeseries_units"),
      .y_shifts = in.row_numbers("timeseries_yshift"),
      .x_shifts = in.row_numbers("timeseries_xshift"),
      .shown = in.row_numbers("timeseries_checkState"),
      .dflow_variables = in.row_texts("timeseries_dflowvar"),
      .layers = in.row_numbers("timeseries_layer"),
      .line_styles = in.row_numbers("timeseries_linestyle"),
  };
}

std::optional<LegacyDflowChoice> dflow_choice(const RowColumns& columns,
                                              Settings& settings) {
  auto variable = settings.text<std::string>(
      LegacySetting::dflow_variable, columns.dflow_variables,
      [](std::string_view text) {
        return core::is_valid_utf8(text) ? std::optional{std::string{text}}
                                         : std::nullopt;
      });
  // v4 wrote a layer for every row: it means something only with a variable.
  return std::move(variable).transform([&](std::string&& name) {
    return LegacyDflowChoice{
        .variable = std::move(name),
        .layer = settings.number(
            LegacySetting::dflow_layer, columns.layers, 1, [](double value) {
              return whole_number(value).and_then([](int layer) {
                return layer >= 1 ? std::optional{layer} : std::nullopt;
              });
            })};
  });
}

std::optional<LegacyKindHint> kind_hint(const RowColumns& columns,
                                        Settings& settings) {
  if (columns.kind_words) {
    return settings.text<LegacyKindHint>(LegacySetting::kind,
                                         columns.kind_words, kind_of_word);
  }
  // Line styles came long after 3.0.2.
  const bool maybe_3_0_2 = not columns.line_styles;
  return settings.number(LegacySetting::kind, columns.kind_numbers,
                         std::optional<LegacyKindHint>{},
                         [maybe_3_0_2](double value) {
                           return whole_number(value)
                               .and_then([maybe_3_0_2](int number) {
                                 return kind_of_number(number, maybe_3_0_2);
                               })
                               .transform([](const LegacyKindHint& hint) {
                                 return std::optional{hint};
                               });
                         });
}

core::Calibration calibration(const RowColumns& columns, Settings& settings) {
  const double scale = settings.number(LegacySetting::multiplier,
                                       columns.multipliers, 1.0, any_number);
  const double offset = settings.number(LegacySetting::y_shift,
                                        columns.y_shifts, 0.0, any_number);
  // Both are finite: a Sample's value always is.
  return core::Calibration::make({.scale = scale, .offset = offset})
      .value_or(core::Calibration{});
}

std::optional<LegacyPath> station_file(const RowColumns& columns,
                                       std::size_t row,
                                       const std::filesystem::path& folder,
                                       Settings& settings) {
  // "No station file" went through QDir::relativeFilePath like any other,
  // which made it ".".
  if (columns.station_files and columns.station_files->at(row) == ".") {
    return std::nullopt;
  }
  return settings.text<LegacyPath>(
      LegacySetting::station_file, columns.station_files,
      [&folder](std::string_view text) -> std::optional<LegacyPath> {
        auto path = resolve_legacy_path(text, folder);
        return path ? std::optional{*std::move(path)} : std::nullopt;
      });
}

std::expected<LegacyRow, RowFault> make_row(const RowColumns& columns,
                                            std::size_t row,
                                            const std::filesystem::path& folder,
                                            Mended& mended) {
  Settings settings{row};
  // First, since a row without a file has it too.
  std::string name =
      settings
          .text<std::string>(LegacySetting::name, columns.names,
                             [&mended](std::string_view text) {
                               return std::optional{mended(text)};
                             })
          .value_or(std::string{});
  auto file = resolve_legacy_path(columns.files.at(row), folder);
  if (not file) {
    return std::unexpected{
        RowFault{.why = file.error(), .name = std::move(name)}};
  }
  LegacyRow out{
      .file = *std::move(file),
      .name = std::move(name),
      .color = settings.text<LegacyColor>(LegacySetting::color, columns.colors,
                                          parse_color),
      .kind = kind_hint(columns, settings),
      .cold_start = settings.text<core::Time>(LegacySetting::cold_start,
                                              columns.cold_starts, parse_time),
      .station_file = station_file(columns, row, folder, settings),
      .crs = settings.number(LegacySetting::crs, columns.crs,
                             core::Epsg::wgs84(), parse_crs),
      .calibration = calibration(columns, settings),
      .time_shift = settings.number(LegacySetting::time_shift, columns.x_shifts,
                                    std::chrono::milliseconds{0}, parse_shift),
      .shown = settings.number(
          LegacySetting::shown, columns.shown, true,
          [](double value) { return std::optional{value == 1.0}; }),
      .dflow = dflow_choice(columns, settings),
      .line_style =
          settings.number(LegacySetting::line_style, columns.line_styles,
                          LegacyLineStyle::solid, parse_line_style),
      .unusable = {}};
  out.unusable = std::move(settings).take();
  return out;
}

// ---- the chart -------------------------------------------------------------

struct ChartValues {
  Texts title;
  Texts x_label;
  Texts y_label;
  Numbers all_days;
  Texts first_day;
  Texts last_day;
  Numbers auto_y;
  Numbers y_min;
  Numbers y_max;
};

ChartValues read_chart(Variables& in) {
  // Not timeseries_precision: v4 wrote a constant and never used it.
  return {
      .title = in.one_text("timeseries_plottitle"),
      .x_label = in.one_text("timeseries_xlabel"),
      .y_label = in.one_text("timeseries_ylabel"),
      .all_days = in.one_number("timeseries_autodate"),
      .first_day = in.one_text("timeseries_startdate"),
      .last_day = in.one_text("timeseries_enddate"),
      .auto_y = in.one_number("timeseries_autoy"),
      .y_min = in.one_number("timeseries_ymin"),
      .y_max = in.one_number("timeseries_ymax"),
  };
}

// Whether v4's check box for "choose it from the data" was off.
bool is_off(const Numbers& check) {
  return check and check->front().value() == 0.0;
}

std::optional<LegacyDays> chart_days(const ChartValues& chart,
                                     Settings& settings) {
  if (not is_off(chart.all_days)) {
    return std::nullopt;
  }
  const auto stored = [](const Texts& text) {
    return text ? std::string_view{text->front()} : std::string_view{};
  };
  const std::string_view first_text = stored(chart.first_day);
  const std::string_view last_text = stored(chart.last_day);
  const auto first = parse_time(first_text);
  const auto last = parse_time(last_text);
  if (not first or not last or *last < *first) {
    settings.report(
        LegacySetting::days,
        std::format("{} to {}", shown_text(first_text), shown_text(last_text)));
    return std::nullopt;
  }
  return LegacyDays{.first = std::chrono::floor<std::chrono::days>(*first),
                    .last = std::chrono::floor<std::chrono::days>(*last)};
}

std::optional<LegacyYRange> chart_y_range(const ChartValues& chart,
                                          Settings& settings) {
  if (not is_off(chart.auto_y)) {
    return std::nullopt;
  }
  const auto stored = [](const Numbers& number) {
    return number ? number->front().value() : std::nullopt;
  };
  const auto min = stored(chart.y_min);
  const auto max = stored(chart.y_max);
  if (not min or not max or not(*min < *max)) {
    const auto word = [](std::optional<double> value) {
      return value ? std::format("{}", *value) : std::string{"?"};
    };
    settings.report(LegacySetting::y_range,
                    std::format("{} to {}", word(min), word(max)));
    return std::nullopt;
  }
  return LegacyYRange{.min = *min, .max = *max};
}

// ---- the session -----------------------------------------------------------

Read<LegacySession> make_session(const RowColumns& columns,
                                 const ChartValues& chart,
                                 const std::filesystem::path& folder,
                                 std::vector<Warning> warnings) {
  Mended names{"timeseries_names"};
  auto rows =
      core::to_vector(std::views::iota(std::size_t{0}, columns.files.size()) |
                      std::views::transform([&](std::size_t row) {
                        return make_row(columns, row, folder, names);
                      }));
  names.warn(warnings);

  Settings settings{0};
  const auto label = [&](LegacySetting setting, const Texts& text,
                         nc::NcNameRef variable) {
    Mended mended{variable};
    auto value = settings.text<std::string>(
        setting, text, [&mended](std::string_view found) {
          return std::optional{mended(found)};
        });
    mended.warn(warnings);
    return std::move(value).value_or(std::string{});
  };
  LegacySession out{.rows = std::move(rows),
                    .title = label(LegacySetting::title, chart.title,
                                   nc::literal("timeseries_plottitle")),
                    .x_label = label(LegacySetting::x_label, chart.x_label,
                                     nc::literal("timeseries_xlabel")),
                    .y_label = label(LegacySetting::y_label, chart.y_label,
                                     nc::literal("timeseries_ylabel")),
                    .days = chart_days(chart, settings),
                    .y_range = chart_y_range(chart, settings),
                    .unusable = {}};
  out.unusable = std::move(settings).take();
  return {.value = std::move(out), .warnings = std::move(warnings)};
}

// The limits of a file that anyone may have sent. One string at a time: rows
// may all name one long string, which the library would copy for each before
// its length can be asked, and `max_result_bytes` counts after each block.
ReadLimits session_limits(const ReadLimits& asked) {
  constexpr std::size_t variable_bytes = std::size_t{16} << 20U;
  return {.max_elements = std::min(asked.max_elements, max_legacy_rows),
          .max_att_bytes = asked.max_att_bytes,
          .max_text_bytes = asked.max_text_bytes,
          .slab_elements = 1,
          .max_result_bytes = std::min(asked.max_result_bytes, variable_bytes)};
}

std::expected<Read<LegacySession>, Error> read_open(
    const nc::File& file, const std::filesystem::path& folder,
    const StopToken& stop) {
  const auto rows = detail::require_dim(file, row_dimension);
  if (not rows) {
    return std::unexpected{rows.error()};
  }
  const auto files = detail::require_var(file, file_variable);
  if (not files) {
    return std::unexpected{files.error()};
  }
  if (auto shape = detail::require_shape(*files, {rows->id}); not shape) {
    return std::unexpected{std::move(shape).error()};
  }
  if (rows->length > file.limits().max_elements) {
    return detail::fail(detail::nc_fault(file, WrapperFault::too_large,
                                         NcOp::inquire, row_dimension.view()));
  }
  auto paths = file.read_strings(file_variable, stop);
  if (not paths) {
    return std::unexpected{std::move(paths).error()};
  }
  Variables in{file, *rows, stop};
  const RowColumns columns = read_columns(in, *std::move(paths));
  const ChartValues chart = read_chart(in);
  return std::move(in).finish().transform([&](std::vector<Warning>&& warnings) {
    return make_session(columns, chart, folder, std::move(warnings));
  });
}

}  // namespace

FileType file_type_of(LegacyFileKind kind) noexcept {
  switch (kind) {
    case LegacyFileKind::adcirc_netcdf:
      return FileType::adcirc_netcdf;
    case LegacyFileKind::dflow_netcdf:
      return FileType::dflow_netcdf;
    case LegacyFileKind::station_netcdf:
      return FileType::legacy_station_netcdf;
    case LegacyFileKind::adcirc_ascii:
      return FileType::adcirc_ascii;
    case LegacyFileKind::imeds:
      return FileType::imeds;
  }
  std::unreachable();
}

std::expected<Read<LegacySession>, Error> read_legacy_session(
    const std::filesystem::path& path, const ReadContext& ctx) {
  return detail::with_file(
      path, session_limits(ctx.limits), [&](const nc::File& file) {
        return read_open(file, path.parent_path(), ctx.stop);
      });
}

}  // namespace mov::io
