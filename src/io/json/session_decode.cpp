// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "session_decode.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "../session_text.hpp"
#include "decode.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/io/detail/json.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/session_header.hpp"
#include "mov/io/detail/station_catalog_text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"
#include "session_decode.hpp"
#include "session_keep.hpp"
#include "session_reader.hpp"

namespace mov::io::detail::session {

namespace {

// The line as JSON, keeping what `keep` names.
[[nodiscard]] std::expected<Value, Error> parsed(std::string_view line,
                                                 const Keep& keep,
                                                 const ReadContext& ctx) {
  return json::parse(line, keep, {.limits = {}, .stop = ctx.stop})
      .transform(
          [](json::Document document) { return std::move(document.root); });
}

}  // namespace

// ---- the lines in turn
// -------------------------------------------------------

Error at_line(Error error, std::size_t number) {
  if (const auto* const parse = std::get_if<ParseError>(&error)) {
    return ParseError::make(parse->code(),
                            {.line = number, .column = parse->column()},
                            parse->context());
  }
  return error;
}

std::expected<void, Error> LineDecoder::first(std::string_view line,
                                              const ReadContext& ctx) {
  // Whatever else is in it, a file without this line is no session.
  if (not is_session_header(line)) {
    return fail(format_error(FormatErrc::not_this_format, ""));
  }
  const auto root = parsed(line, first_keep, ctx);
  if (not root) {
    return std::unexpected{root.error()};
  }
  const auto version = json::identify(*root, session_format, session_major);
  if (not version) {
    return std::unexpected{version.error()};
  }
  newer_ = version->minor > session_minor;
  if (newer_) {
    warnings_.push_back({.code = WarningCode::minor_newer,
                         .subject = std::to_string(version->major) + "." +
                                    std::to_string(version->minor)});
  }
  Reader read{line, newer_};
  read.note_unknown(*root, first_keep, "");
  const auto features =
      read.required(*root, "requires").and_then([&read](const Value* list) {
        return read.array_of(*list);
      });
  if (not features) {
    return std::unexpected{features.error().error};
  }
  // This version has no feature that a file must name.
  if (not(*features)->empty()) {
    const auto name = read.string_of((*features)->front());
    return name ? fail(format_error(FormatErrc::unsupported_feature,
                                    subject_of(*name)))
                : std::unexpected{name.error().error};
  }
  if (const auto unknown = read.unknowns().first(); unknown and not newer_) {
    return std::unexpected{read.fault(ParseErrc::bad_member, *unknown).error};
  }
  unknowns_.add_counts(read.unknowns());
  return {};
}

std::expected<HeaderDraft, Error> LineDecoder::header(std::string_view line,
                                                      const ReadContext& ctx) {
  const auto root = parsed(line, header_keep, ctx);
  if (not root) {
    return std::unexpected{root.error()};
  }
  Reader read{line, newer_};
  auto header = read.header_of(*root, warnings_);
  if (not header) {
    return std::unexpected{std::move(header).error().error};
  }
  if (const auto unknown = read.unknowns().first(); unknown and not newer_) {
    return std::unexpected{read.fault(ParseErrc::bad_member, *unknown).error};
  }
  unknowns_.add_counts(read.unknowns());
  return *std::move(header);
}

std::expected<OtherLine, Error> LineDecoder::other(std::string_view line,
                                                   std::size_t number,
                                                   MemoryBudget& budget,
                                                   const ReadContext& ctx) {
  const auto root = parsed(line, line_keep, ctx);
  if (not root) {
    return std::unexpected{at_line(root.error(), number)};
  }
  Reader read{line, newer_};
  auto decoded = [&]() -> Decoded<OtherLine> {
    const auto members = read.object_of(*root);
    if (not members) {
      return std::unexpected{members.error()};
    }
    read.note_unknown(*root, line_keep, "");
    // One of the four that it knows.
    const auto is_known = [](const json::Member& m) {
      return std::ranges::contains(line_fields, std::string_view{m.name},
                                   &Field::name);
    };
    const auto known = std::ranges::find_if(**members, is_known);
    if (known == (*members)->end()) {
      if (not newer_) {
        return std::unexpected{read.fault(ParseErrc::bad_member, *root)};
      }
      return UnknownLine{};
    }
    if (std::ranges::count_if(**members, is_known) > 1) {
      return std::unexpected{read.fault(ParseErrc::bad_member, *root)};
    }
    const auto as_line = [](auto part) { return OtherLine{std::move(part)}; };
    if (known->name == "answer") {
      // Its text is what it takes: the names and descriptions of a site's
      // series have no limit of their own.
      if (not budget.take(line.size(), 1)) {
        return std::unexpected{read.fault(ParseErrc::too_large, *root)};
      }
      return read.answer_of(known->value, warnings_).transform(as_line);
    }
    if (known->name == "axis") {
      return read.axis_of(known->value, budget).transform(as_line);
    }
    return (known->name == "series" ? read.series_line_of(known->value, budget)
                                    : read.mark_line_of(known->value, budget))
        .transform(as_line);
  }();
  if (not decoded) {
    return std::unexpected{at_line(std::move(decoded).error().error, number)};
  }
  if (const auto unknown = read.unknowns().first(); unknown and not newer_) {
    return std::unexpected{
        at_line(read.fault(ParseErrc::bad_member, *unknown).error, number)};
  }
  unknowns_.add_counts(read.unknowns());
  return *std::move(decoded);
}

std::vector<Warning> LineDecoder::warnings() && {
  unknowns_.report(warnings_);
  return std::move(warnings_);
}

}  // namespace mov::io::detail::session
