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
#include <variant>
#include <vector>

#include "model_netcdf.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/utf8.hpp"
#include "mov/io/detail/checked_product.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/station_names.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/warning.hpp"

namespace mov::io {

namespace {

// ---- the variables ---------------------------------------------------------

// A variable the file has and that is not v4's or cannot be read.
struct Unreadable {};
// A variable of the file, one element per row (or one, of the chart); nullopt
// when the file has none.
template <class T>
using Column = std::expected<std::optional<std::vector<T>>, Unreadable>;
using Texts = Column<std::string>;
using Numbers = Column<core::Sample>;

// Its values, when it has any.
template <class T>
const std::vector<T>* values_of(const Column<T>& column) {
  return column and *column ? &**column : nullptr;
}
// Whether the file has the variable, readable or not.
template <class T>
bool is_there(const Column<T>& column) {
  return not column or column->has_value();
}

constexpr nc::NcNameRef row_dimension = nc::literal("ntimeseries");
constexpr nc::NcNameRef file_variable = nc::literal("timeseries_filename");

bool is_number(nc::Type type) {
  constexpr std::array types{nc::Type::byte, nc::Type::short_, nc::Type::int_,
                             nc::Type::float_, nc::Type::double_};
  return std::ranges::contains(types, type);
}

bool is_text(nc::Type type) { return type == nc::Type::string; }

// The shapes of v4's variables: over the rows, and one element.
struct OverRows {
  int row_dim;
  bool operator()(const std::vector<nc::DimInfo>& dims) const {
    return dims.size() == 1 and dims.front().id == row_dim;
  }
};
bool is_single(const std::vector<nc::DimInfo>& dims) {
  return std::ranges::all_of(
      dims, [](std::size_t length) { return length == 1; },
      &nc::DimInfo::length);
}

// What no variable may cost less than the whole reading: the user's own stop,
// and a file made to exhaust the memory.
bool is_fatal(const Error& error) {
  const auto* const nc = std::get_if<NcError>(&error);
  return std::holds_alternative<Cancelled>(error) or
         (nc != nullptr and nc->status == NcStatus{WrapperFault::too_large});
}

// A chunk is read whole, however few of its elements are asked for or written:
// `too_large` when its elements are more than the most rows. netCDF-C's own
// chunks for the unlimited dimension of a session without rows are 512 strings.
std::expected<void, Error> check_chunks(const nc::File& file,
                                        const nc::VarInfo& var) {
  const auto chunks = file.chunk_shape(var.name);
  if (not chunks) {
    return std::unexpected{Error{chunks.error()}};
  }
  if (*chunks and detail::checked_product(**chunks).value_or(
                      max_legacy_rows + 1) > max_legacy_rows) {
    return detail::fail(detail::nc_fault(file, WrapperFault::too_large,
                                         NcOp::inquire, var.name.view()));
  }
  return {};
}

// The optional variables of an open session, read one after the other. One that
// cannot be read is Unreadable, with a warning. A fatal error stops the
// reading: after it every variable is absent, and the caller asks for it once,
// at the end.
class Variables {
 public:
  // `file` and `stop` outlive it.
  Variables(const nc::File& file, const nc::DimInfo& rows,
            const StopToken& stop) noexcept
      : file_{&file}, stop_{&stop}, over_rows_{.row_dim = rows.id} {}

  [[nodiscard]] Texts row_texts(nc::NcNameRef name) {
    return texts(name, over_rows_);
  }
  [[nodiscard]] Numbers row_numbers(nc::NcNameRef name) {
    return numbers(name, over_rows_);
  }
  [[nodiscard]] Texts one_text(nc::NcNameRef name) {
    return texts(name, is_single);
  }
  [[nodiscard]] Numbers one_number(nc::NcNameRef name) {
    return numbers(name, is_single);
  }

  // Whether the file has `name` as a text: v4 wrote the kind in both ways. An
  // error is left to the reading of it.
  [[nodiscard]] bool has_text(nc::NcNameRef name) const {
    const auto var = file_->find_var(name);
    return var and *var and is_text((*var)->type);
  }

  [[nodiscard]] std::expected<std::vector<Warning>, Error> finish() && {
    if (error_) {
      return std::unexpected{*std::move(error_)};
    }
    return std::move(warnings_);
  }

 private:
  template <class Fits>
  Texts texts(nc::NcNameRef name, Fits fits) {
    return column<std::string>(name, is_text, fits, [&](const nc::VarInfo&) {
      return file_->read_strings(name, *stop_);
    });
  }
  template <class Fits>
  Numbers numbers(nc::NcNameRef name, Fits fits) {
    return column<core::Sample>(
        name, is_number, fits, [&](const nc::VarInfo& var) {
          return file_->read_samples(name, nc::whole(var), *stop_);
        });
  }

  template <class T, class Fits, class Read>
  Column<T> column(nc::NcNameRef name, bool (*is_type)(nc::Type), Fits fits,
                   Read read) {
    if (error_) {
      return std::nullopt;
    }
    const auto var = file_->find_var(name);
    if (not var) {
      return lost(name, Error{var.error()});
    }
    if (not *var) {
      return std::nullopt;
    }
    if (not is_type((*var)->type) or not fits((*var)->dims)) {
      return skipped(name);
    }
    std::expected<std::vector<T>, Error> values =
        check_chunks(*file_, **var).and_then([&] { return read(**var); });
    if (not values) {
      return lost(name, std::move(values).error());
    }
    return std::optional{*std::move(values)};
  }

  std::unexpected<Unreadable> lost(nc::NcNameRef name, Error error) {
    if (is_fatal(error)) {
      error_ = std::move(error);
      return std::unexpected{Unreadable{}};
    }
    return skipped(name);
  }
  std::unexpected<Unreadable> skipped(nc::NcNameRef name) {
    warnings_.push_back({.code = WarningCode::skipped_variable,
                         .subject = std::string{name.view()}});
    return std::unexpected{Unreadable{}};
  }

  const nc::File* file_;
  const StopToken* stop_;
  OverRows over_rows_;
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

// Collects what cannot be used while a row is put together.
class Settings {
 public:
  explicit Settings(std::size_t row) noexcept : row_{row} {}

  // What `parse` (double -> optional<T>) makes of this row's number; nullopt
  // without the variable, and, reported, when it makes nothing.
  template <class Parse>
  [[nodiscard]] auto number(LegacySetting setting, const Numbers& column,
                            Parse parse) -> decltype(parse(0.0)) {
    const auto* const values = values_of(column);
    if (values == nullptr) {
      report_unreadable(setting, column);
      return std::nullopt;
    }
    const std::optional<double> value = values->at(row_).value();
    auto parsed = value.and_then(parse);
    if (not parsed) {
      report(setting, value ? std::format("{}", *value) : std::string{});
    }
    return parsed;
  }

  // The same for a text (`parse`: string_view -> optional<T>). An empty one
  // says nothing.
  template <class Parse>
  [[nodiscard]] auto text(LegacySetting setting, const Texts& column,
                          Parse parse) -> decltype(parse(std::string_view{})) {
    const auto* const values = values_of(column);
    if (values == nullptr) {
      report_unreadable(setting, column);
      return std::nullopt;
    }
    const std::string& value = values->at(row_);
    if (value.empty()) {
      return std::nullopt;
    }
    auto parsed = value.size() <= max_legacy_text_bytes
                      ? parse(std::string_view{value})
                      : std::nullopt;
    if (not parsed) {
      report(setting, value);
    }
    return parsed;
  }

  [[nodiscard]] std::vector<UnusableSetting> take() && {
    return std::move(unusable_);
  }

 private:
  void report(LegacySetting setting, std::string_view found) {
    unusable_.push_back({.setting = setting, .found = shown_text(found)});
  }
  template <class T>
  void report_unreadable(LegacySetting setting, const Column<T>& column) {
    if (not column) {
      report(setting, {});
    }
  }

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
    const auto [stopped, ec] = std::from_chars(
        digits.data(), digits.data() + digits.size(), value, 16);
    return ec == std::errc{} and stopped == digits.data() + digits.size()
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

// v4 stored its Qt::PenStyle, and drew any number but these solid.
std::optional<LineStyle> parse_line_style(double value) {
  constexpr double dash = 2.0;
  constexpr double dash_dot = 3.0;
  constexpr double dash_dot_dot = 4.0;
  if (value == dash) {
    return LineStyle::long_dashes;
  }
  return value == dash_dot or value == dash_dot_dot ? LineStyle::dotted
                                                    : LineStyle::solid;
}

// ---- the kind of file ------------------------------------------------------

// The numbers v4 gave its kinds (docs/legacy-formats.md 10.5): 3.0.0 and
// 3.0.1; 3.0.2, which did not know its own station netCDF yet; and every
// version since. A number none of them has was their "error".
std::optional<LegacyKindHint> kind_of_number(int number) {
  using enum LegacyFileKind;
  switch (number) {
    case -99990:
    case 0:
      return LegacyKindHint{adcirc_netcdf};
    case -99991:
    case 1:
      return LegacyKindHint{dflow_netcdf};
    case -99992:
      return LegacyKindHint{adcirc_ascii};
    case -99993:
    case 4:  // the "error" of 3.0.2, which named no kind
      return LegacyKindHint{imeds};
    case 2:
      return LegacyKindHint{adcirc_ascii, station_netcdf};
    case 3:
      return LegacyKindHint{adcirc_ascii, imeds};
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
  const auto known = std::ranges::find_if(words, [word](const Word& w) {
    return core::ascii::equal_ignore_case(w.word, word);
  });
  if (known != words.end()) {
    return LegacyKindHint{known->kind};
  }
  const auto number = detail::parse_int<int>(word);
  return number ? kind_of_number(*number) : std::nullopt;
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
  Numbers line_styles;
  Texts dflow_variables;
  Numbers layers;
};

RowColumns read_columns(Variables& in, std::vector<std::string> files) {
  constexpr nc::NcNameRef kind = nc::literal("timeseries_filetype");
  const bool words = in.has_text(kind);
  return {
      .files = std::move(files),
      .names = in.row_texts("timeseries_names"),
      .colors = in.row_texts("timeseries_colors"),
      .kind_words = words ? in.row_texts(kind) : Texts{},
      .kind_numbers = words ? Numbers{} : in.row_numbers(kind),
      .cold_starts = in.row_texts("timeseries_coldstartdate"),
      .station_files = in.row_texts("timeseries_stationfile"),
      .crs = in.row_numbers("timeseries_epsg"),
      .multipliers = in.row_numbers("timeseries_units"),
      .y_shifts = in.row_numbers("timeseries_yshift"),
      .x_shifts = in.row_numbers("timeseries_xshift"),
      .shown = in.row_numbers("timeseries_checkState"),
      .line_styles = in.row_numbers("timeseries_linestyle"),
      .dflow_variables = in.row_texts("timeseries_dflowvar"),
      .layers = in.row_numbers("timeseries_layer"),
  };
}

std::optional<LegacyDflowChoice> dflow_choice(const RowColumns& columns,
                                              Settings& settings) {
  auto variable = settings.text(
      LegacySetting::dflow_variable, columns.dflow_variables,
      [](std::string_view text) {
        return core::is_valid_utf8(text) ? std::optional{std::string{text}}
                                         : std::nullopt;
      });
  // v4 wrote a layer for every row: it means something only with a variable.
  return std::move(variable).transform([&](std::string&& name) {
    return LegacyDflowChoice{
        .variable = std::move(name),
        .layer =
            settings
                .number(LegacySetting::dflow_layer, columns.layers,
                        [](double value) {
                          return whole_number(value).and_then([](int layer) {
                            return layer >= 1 ? std::optional{layer}
                                              : std::nullopt;
                          });
                        })
                .value_or(1)};
  });
}

std::optional<LegacyKindHint> kind_hint(const RowColumns& columns,
                                        Settings& settings) {
  if (is_there(columns.kind_words)) {
    return settings.text(LegacySetting::kind, columns.kind_words, kind_of_word);
  }
  return settings.number(LegacySetting::kind, columns.kind_numbers,
                         [](double value) {
                           return whole_number(value).and_then(kind_of_number);
                         });
}

std::optional<core::Calibration> calibration(const RowColumns& columns,
                                             Settings& settings) {
  const auto scale = settings.number(LegacySetting::multiplier,
                                     columns.multipliers, any_number);
  const auto offset =
      settings.number(LegacySetting::y_shift, columns.y_shifts, any_number);
  const bool scale_lost = not scale and is_there(columns.multipliers);
  const bool offset_lost = not offset and is_there(columns.y_shifts);
  if (scale_lost or offset_lost or (not scale and not offset)) {
    return std::nullopt;
  }
  // Both are finite: a Sample's value always is.
  return core::Calibration::make(
      {.scale = scale.value_or(1.0), .offset = offset.value_or(0.0)});
}

std::optional<LegacyPath> station_file(const RowColumns& columns,
                                       std::size_t row,
                                       const std::filesystem::path& folder,
                                       Settings& settings) {
  // "No station file" went through QDir::relativeFilePath like any other,
  // which made it ".".
  const auto* const files = values_of(columns.station_files);
  if (files != nullptr and files->at(row) == ".") {
    return std::nullopt;
  }
  return settings.text(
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
  std::string name = settings
                         .text(LegacySetting::name, columns.names,
                               [&mended](std::string_view text) {
                                 return std::optional{mended(text)};
                               })
                         .value_or(std::string{});
  auto file = resolve_legacy_path(columns.files.at(row), folder);
  if (not file) {
    return std::unexpected{RowFault{.why = file.error(),
                                    .found = shown_text(columns.files.at(row)),
                                    .name = std::move(name)}};
  }
  LegacyRow out{
      .file = *std::move(file),
      .name = std::move(name),
      .color = settings.text(LegacySetting::color, columns.colors, parse_color),
      .kind = kind_hint(columns, settings),
      .cold_start = settings.text(LegacySetting::cold_start,
                                  columns.cold_starts, parse_time),
      .station_file = station_file(columns, row, folder, settings),
      .crs = settings.number(LegacySetting::crs, columns.crs, parse_crs),
      .calibration = calibration(columns, settings),
      .time_shift = settings.number(LegacySetting::time_shift, columns.x_shifts,
                                    parse_shift),
      .shown =
          settings
              .number(LegacySetting::shown, columns.shown,
                      [](double value) { return std::optional{value == 1.0}; })
              .value_or(true),
      .line_style = settings.number(LegacySetting::line_style,
                                    columns.line_styles, parse_line_style),
      .dflow = dflow_choice(columns, settings),
      .unusable = {}};
  out.unusable = std::move(settings).take();
  return out;
}

// ---- the chart -------------------------------------------------------------

// Whether v4's check box for "choose it from the data" was off; nullopt when
// the file has one and it cannot be read.
std::optional<bool> is_off(const Numbers& check) {
  const auto* const values = values_of(check);
  if (values == nullptr) {
    return check ? std::optional{false} : std::nullopt;
  }
  return values->front().value().transform(
      [](double value) { return value == 0.0; });
}

bool has_text(const Texts& text) {
  const auto* const values = values_of(text);
  return values != nullptr and not values->front().empty();
}

std::expected<std::optional<LegacyDateRange>, DateRangeFault> read_dates(
    Variables& in) {
  const auto limited = is_off(in.one_number("timeseries_autodate"));
  const Texts first_day = in.one_text("timeseries_startdate");
  const Texts last_day = in.one_text("timeseries_enddate");
  if (not limited) {
    return std::unexpected{DateRangeFault{.found = {}}};
  }
  if (not *limited) {
    return std::nullopt;
  }
  const auto stored = [](const Texts& text) {
    const auto* const values = values_of(text);
    return values == nullptr ? std::string_view{}
                             : std::string_view{values->front()};
  };
  const std::string_view first_text = stored(first_day);
  const std::string_view last_text = stored(last_day);
  const auto first = parse_time(first_text);
  const auto last = parse_time(last_text);
  if (not first or not last or *last < *first) {
    return std::unexpected{
        DateRangeFault{.found = std::format("{} to {}", shown_text(first_text),
                                            shown_text(last_text))}};
  }
  return LegacyDateRange{.first = *first, .last = *last};
}

LegacyNotImported read_not_imported(Variables& in) {
  const Texts title = in.one_text("timeseries_plottitle");
  const Texts x_label = in.one_text("timeseries_xlabel");
  const Texts y_label = in.one_text("timeseries_ylabel");
  const Numbers auto_y = in.one_number("timeseries_autoy");
  return {.title = has_text(title),
          .axis_labels = has_text(x_label) or has_text(y_label),
          .y_range = is_off(auto_y).value_or(false)};
}

// ---- the session -----------------------------------------------------------

Read<LegacySession> make_session(const RowColumns& columns, LegacySession chart,
                                 const std::filesystem::path& folder,
                                 std::vector<Warning> warnings) {
  Mended names{"timeseries_names"};
  chart.rows =
      core::to_vector(std::views::iota(std::size_t{0}, columns.files.size()) |
                      std::views::transform([&](std::size_t row) {
                        return make_row(columns, row, folder, names);
                      }));
  names.warn(warnings);
  return {.value = std::move(chart), .warnings = std::move(warnings)};
}

// The limits of a file that anyone may have sent.
ReadLimits session_limits(const ReadLimits& asked) {
  constexpr std::size_t variable_bytes = std::size_t{16} << 20U;
  return {.max_elements = std::min(asked.max_elements, max_legacy_rows),
          .max_att_bytes = asked.max_att_bytes,
          .max_text_bytes = asked.max_text_bytes,
          .slab_elements = asked.slab_elements,
          .string_slab_elements = 1,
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
  auto paths = check_chunks(file, *files).and_then([&] {
    return file.read_strings(file_variable, stop);
  });
  if (not paths) {
    return std::unexpected{std::move(paths).error()};
  }
  Variables in{file, *rows, stop};
  const RowColumns columns = read_columns(in, *std::move(paths));
  LegacySession chart{.rows = {},
                      .dates = read_dates(in),
                      .not_imported = read_not_imported(in)};
  return std::move(in).finish().transform([&](std::vector<Warning>&& warnings) {
    return make_session(columns, std::move(chart), folder, std::move(warnings));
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

bool LegacyKindHint::allows(FileType found) const noexcept {
  return std::ranges::any_of(candidates(), [found](LegacyFileKind kind) {
    return file_type_of(kind) == found;
  });
}

std::expected<Read<LegacySession>, Error> read_legacy_session(
    const std::filesystem::path& path, const ReadContext& ctx) {
  return detail::with_file(
      path, session_limits(ctx.limits), [&](const nc::File& file) {
        return read_open(file, path.parent_path(), ctx.stop);
      });
}

}  // namespace mov::io
