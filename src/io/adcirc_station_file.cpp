// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "adcirc_run.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/station.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/detail/line_cursor.hpp"
#include "mov/io/detail/model_number.hpp"
#include "mov/io/detail/parse_at.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/station_names.hpp"
#include "mov/io/detail/table_error.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/read.hpp"
#include "mov/io/text_file.hpp"
#include "mov/io/warning.hpp"

namespace mov::io {

namespace {

using Line = detail::LineCursor::Line;
using detail::fail;

// The smallest station line ("1 2\n") and so the most lines a text can hold.
constexpr std::size_t min_line_bytes = 4;

constexpr bool is_separator(char c) noexcept {
  return c == ',' or core::ascii::is_space(c);
}

// One line of the station file: lon, lat, then the name.
struct StationLine {
  std::string_view x;
  std::string_view y;
  std::string_view rest;  // what follows the two coordinates
};

std::expected<StationLine, ParseError> split_station_line(const Line& line) {
  std::string_view rest = line.text;
  const auto x = detail::next_word(rest, is_separator);
  const auto y = detail::next_word(rest, is_separator);
  if (not x or not y) {
    return std::unexpected{ParseError::make(ParseErrc::wrong_field_count,
                                            {.line = line.number}, line.text)};
  }
  return StationLine{.x = *x, .y = *y, .rest = rest};
}

// The part of a line after its coordinates that is the name: past the
// separators, without the exclamation mark that may begin it, up to the next
// one (a comment) or a NUL. Commas in it are its own (ADCIRC's `parse`,
// global.F).
std::string_view name_part(std::string_view rest) {
  rest = detail::cut_at_nul(rest);
  rest.remove_prefix(static_cast<std::size_t>(
      std::ranges::find_if_not(rest, is_separator) - rest.begin()));
  if (rest.starts_with('!')) {
    rest.remove_prefix(1);
  }
  return rest.substr(0, rest.find('!'));
}

// A coordinate: what double_at accepts, and the `D` exponent of a Fortran
// number. Anything that is no finite number is double_at's error.
std::expected<double, ParseError> coordinate_at(const Line& line,
                                                std::string_view token) {
  if (const auto number = detail::parse_model_number(token)) {
    if (const auto* const finite = std::get_if<double>(&*number)) {
      return *finite;
    }
  }
  return detail::double_at(line, token);
}

// The position on a station's line; nullopt when it has none.
std::optional<core::Xy> coordinates_of(const Line& line) {
  const auto fields = split_station_line(line);
  if (not fields) {
    return std::nullopt;
  }
  const auto x = coordinate_at(line, fields->x);
  const auto y = coordinate_at(line, fields->y);
  return x and y ? std::optional{core::Xy{.x = *x, .y = *y}} : std::nullopt;
}

// The digits of a count that may be negative: ADCIRC takes its magnitude.
std::string_view magnitude(std::string_view token) {
  const bool negative = token.size() > 1 and token.front() == '-' and
                        core::ascii::is_digit(token[1]);
  return negative ? token.substr(1) : token;
}

// The first field of a line that has the count, and what it says.
struct CountField {
  std::string_view token;
  std::expected<std::size_t, ParseError> count;
};
CountField count_field(const Line& line) {
  std::string_view rest = line.text;
  // A non-blank line has a first field (a line of commas has none).
  const std::string_view token =
      detail::next_word(rest, is_separator).value_or(rest);
  return {.token = token,
          .count = detail::int_at<std::size_t>(line, magnitude(token))};
}

ParseError nothing_in_it() {
  return ParseError::make(ParseErrc::empty_input, {.line = 1}, "");
}

class StationFileReader {
 public:
  StationFileReader(std::string_view text, Projector projector,
                    const ReadContext& ctx, AxisOrder axes)
      : text_{text},
        cursor_{text},
        projector_{std::move(projector)},
        ctx_{ctx},
        axes_{axes} {}

  std::expected<Read<std::vector<core::FileStation>>, Error> read() && {
    const auto count = read_count();
    if (not count) {
      return fail(count.error());
    }
    detail::reserve_capped(stations_, *count, text_.size() / min_line_bytes);
    if (axes_ == AxisOrder::automatic and
        projector_.kind() == CrsKind::geographic) {
      found_ = axes_of_list(*count);
    }
    exchanged_ = axes_ == AxisOrder::exchanged or detail::are_exchanged(found_);
    while (stations_.size() < *count) {
      if (stations_.size() % stations_per_stop_poll == 0 and
          ctx_.stop.stop_requested()) {
        return std::unexpected{Error{Cancelled{}}};
      }
      const auto line = cursor_.next_nonblank();
      if (not line) {
        return fail(too_few());
      }
      if (auto added = add_station(*line); not added) {
        return std::unexpected{std::move(added.error())};
      }
    }
    while (cursor_.next_nonblank()) {
      if (extra_lines_ % stations_per_stop_poll == 0 and
          ctx_.stop.stop_requested()) {
        return std::unexpected{Error{Cancelled{}}};
      }
      ++extra_lines_;
    }
    return std::move(*this).finish();
  }

 private:
  static constexpr std::size_t stations_per_stop_poll = 1024;

  // The first field of the first non-blank line.
  std::expected<std::size_t, ParseError> read_count() {
    const auto line = cursor_.next_nonblank();
    if (not line) {
      return std::unexpected{nothing_in_it()};
    }
    const auto [token, count] = count_field(*line);
    if (count and *count > ctx_.limits.max_elements) {
      return std::unexpected{detail::at(*line, token, ParseErrc::too_large)};
    }
    return count;
  }

  // Which coordinate of the next `count` lines is the longitude. It looks
  // ahead; what is wrong with a line is the reader's to say.
  [[nodiscard]] detail::StationAxes axes_of_list(std::size_t count) const {
    detail::LineCursor ahead = cursor_;
    std::vector<double> x;
    std::vector<double> y;
    detail::reserve_capped(x, count, text_.size() / min_line_bytes);
    detail::reserve_capped(y, count, text_.size() / min_line_bytes);
    // A loop: the cursor gives a line at a time.
    for (std::size_t station = 0; station < count; ++station) {
      const auto line = ahead.next_nonblank();
      const auto at = line ? coordinates_of(*line) : std::nullopt;
      if (not at) {
        break;
      }
      x.push_back(at->x);
      y.push_back(at->y);
    }
    return detail::station_list_axes(x, y);
  }

  [[nodiscard]] ParseError too_few() const {
    return ParseError::make(ParseErrc::count_mismatch,
                            {.line = cursor_.lines_read()}, "too few stations");
  }

  std::expected<void, Error> add_station(const Line& line) {
    const auto fields = split_station_line(line);
    if (not fields) {
      return fail(fields.error());
    }
    const auto x = coordinate_at(line, fields->x);
    const auto y = coordinate_at(line, fields->y);
    if (not x) {
      return fail(x.error());
    }
    if (not y) {
      return fail(y.error());
    }
    const core::Xy at =
        exchanged_ ? core::Xy{.x = *y, .y = *x} : core::Xy{.x = *x, .y = *y};
    const auto where = projector_.to_location(at);
    if (not where) {
      return fail_position(line, *fields, where.error());
    }
    return append(*where, at, fields->rest);
  }

  // A transformation PROJ could not make is a FormatError of that station; a
  // position that is not a Location is a ParseError at its field.
  [[nodiscard]] std::expected<void, Error> fail_position(
      const Line& line, const StationLine& fields,
      const ToLocationError& why) const {
    if (const auto* location = std::get_if<core::LocationError>(&why)) {
      return fail(detail::position_at(line, exchanged_ ? fields.y : fields.x,
                                      exchanged_ ? fields.x : fields.y,
                                      *location));
    }
    return fail(detail::to_format_error(std::get<ProjectionError>(why),
                                        stations_.size()));
  }

  std::expected<void, Error> append(const core::Location& where, core::Xy xy,
                                    std::string_view rest) {
    const std::size_t index = stations_.size();
    // The name was cut at a NUL by name_part, so only bad UTF-8 is left.
    detail::CleanedText name =
        detail::replace_invalid_utf8(detail::simplified(name_part(rest)));
    if (name.replaced) {
      ++names_repaired_;
    }
    const std::string id = std::to_string(index);
    auto key = core::StationKey::make(id);
    if (not key) {
      return fail(detail::to_format_error(key.error(), index));
    }
    std::optional<core::NativePoint> native;
    if (projector_.crs() != core::Epsg::wgs84()) {
      // Finite by construction: coordinate_at accepts no NaN or infinity.
      if (auto point = core::NativePoint::make(xy, projector_.crs())) {
        native = *point;
      }
    }
    stations_.push_back({.id = *std::move(key),
                         .name = std::move(name.text),
                         .location = where,
                         .native = native,
                         .source = core::DataSource::adcirc});
    return {};
  }

  Read<std::vector<core::FileStation>> finish() && {
    std::vector<Warning> warnings;
    append_if_counted(warnings, {.code = WarningCode::extra_station_lines,
                                 .subject = {},
                                 .count = extra_lines_});
    append_if_counted(warnings, {.code = WarningCode::invalid_utf8_replaced,
                                 .subject = {},
                                 .count = names_repaired_});
    if (auto axes = detail::axes_warning(found_, stations_.size())) {
      warnings.push_back(std::move(*axes));
    }
    if (auto approximate = projector_.approximation_warning()) {
      warnings.push_back(std::move(*approximate));
    }
    return {.value = std::move(stations_), .warnings = std::move(warnings)};
  }

  std::string_view text_;
  detail::LineCursor cursor_;
  Projector projector_;
  const ReadContext& ctx_;
  AxisOrder axes_;
  detail::StationAxes found_{detail::StationAxes::as_written};
  bool exchanged_{false};  // the second coordinate is the longitude
  std::vector<core::FileStation> stations_;
  std::size_t names_repaired_{0};
  std::size_t extra_lines_{0};
};

}  // namespace

std::expected<AdcircStationOutline, ParseError> parse_adcirc_station_outline(
    std::string_view text) {
  detail::LineCursor cursor{text};
  const auto line = cursor.next_nonblank();
  if (not line) {
    return std::unexpected{nothing_in_it()};
  }
  return count_field(*line).count.transform([&cursor](std::size_t count) {
    AdcircStationOutline out{.stations = count};
    if (const auto station = cursor.next_nonblank(); count > 0 and station) {
      out.first = coordinates_of(*station);
    }
    return out;
  });
}

std::expected<AdcircStationOutline, Error> read_adcirc_station_outline(
    const std::filesystem::path& path) {
  // The count and one station.
  constexpr std::size_t outline_bytes = 4096;
  return read_file_prefix(path, outline_bytes)
      .and_then([](const FilePrefix& start) {
        return parse_adcirc_station_outline(start.bytes)
            .transform_error(lift<Error>);
      });
}

std::expected<Read<std::vector<core::FileStation>>, Error>
parse_adcirc_station_file(std::string_view text, core::Epsg crs,
                          const ReadContext& ctx, AxisOrder axes) {
  auto projector = Projector::make(crs);
  if (not projector) {
    return fail(detail::to_format_error(projector.error(), std::nullopt));
  }
  return StationFileReader{text, *std::move(projector), ctx, axes}.read();
}

std::expected<Read<std::vector<core::FileStation>>, Error>
read_adcirc_station_file(const std::filesystem::path& path, core::Epsg crs,
                         const ReadContext& ctx, AxisOrder axes) {
  return read_text_file(path, ctx).and_then([&](const std::string& text) {
    return parse_adcirc_station_file(text, crs, ctx, axes);
  });
}

}  // namespace mov::io
