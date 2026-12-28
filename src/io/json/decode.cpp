// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "decode.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/json.hpp"
#include "mov/io/detail/json_write.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/error.hpp"
#include "mov/io/warning.hpp"

namespace mov::io::detail::json {

namespace {

constexpr std::array usgs_series_fields{
    Field{.name = "id", .keep = &leaf},
    Field{.name = "parameter", .keep = &leaf},
    Field{.name = "statistic", .keep = &leaf},
    Field{.name = "sublocation", .keep = &leaf},
    Field{.name = "parameter_name", .keep = &leaf},
    Field{.name = "description", .keep = &leaf},
    Field{.name = "primary", .keep = &leaf},
    Field{.name = "unit", .keep = &leaf},
    Field{.name = "first", .keep = &leaf},
    Field{.name = "last", .keep = &leaf}};
}  // namespace

constinit const Keep usgs_series_keep{.fields = usgs_series_fields,
                                      .unknown_names = true};

// ---- unknown content
// -------------------------------------------------------

void Unknowns::add(std::string path, std::size_t offset, std::size_t count) {
  first_ = std::min(first_.value_or(offset), offset);
  if (const auto found = counts_.find(path); found != counts_.end()) {
    found->second += count;
  } else if (counts_.size() < max_paths) {
    counts_.emplace(std::move(path), count);
  } else {
    other_ += count;
  }
}

void Unknowns::add_counts(const Unknowns& other) {
  for (const auto& [path, count] : other.counts_) {
    add(path, 0, count);
  }
  other_ += other.other_;
}

void Unknowns::report(std::vector<Warning>& warnings) const {
  std::ranges::transform(
      counts_, std::back_inserter(warnings), [](const auto& counted) {
        const auto& [path, count] = counted;
        return Warning{.code = WarningCode::newer_content_ignored,
                       .subject = path,
                       .count = count};
      });
  append_if_counted(warnings, {.code = WarningCode::newer_content_ignored,
                               .subject = "other",
                               .count = other_});
}

// ---- members
// ---------------------------------------------------------------

// Records the members of `object` that `keep` does not name.
void Decoder::note_unknown(const Value& object, const Keep& keep,
                           std::string_view path) {
  const Object* members = as_object(object);
  if (members == nullptr) {
    return;
  }
  for (const Member& m : *members) {
    if (not std::ranges::contains(keep.fields, std::string_view{m.name},
                                  &Field::name)) {
      const std::string name = subject_of(m.name);
      unknowns_.add(path.empty() ? name : std::string{path} + "." + name,
                    m.key_offset);
    }
  }
}

Decoded<const Value*> Decoder::required(const Value& object,
                                        std::string_view name) const {
  const Value* v = member(object, name);
  if (v == nullptr) {
    return std::unexpected{fault(ParseErrc::bad_member, object)};
  }
  return v;
}

Decoded<const Object*> Decoder::object_of(const Value& v) const {
  const Object* o = as_object(v);
  if (o == nullptr) {
    return std::unexpected{fault(ParseErrc::bad_member, v)};
  }
  return o;
}

Decoded<const Array*> Decoder::array_of(const Value& v) const {
  const Array* a = as_array(v);
  if (a == nullptr) {
    return std::unexpected{fault(ParseErrc::bad_member, v)};
  }
  return a;
}

Decoded<std::string_view> Decoder::string_of(const Value& v) const {
  const std::string* s = as_string(v);
  if (s == nullptr) {
    return std::unexpected{fault(ParseErrc::bad_member, v)};
  }
  return std::string_view{*s};
}

Decoded<double> Decoder::number_of(const Value& v) const {
  const std::optional<double> d = as_double(v);
  if (not d) {
    return std::unexpected{fault(ParseErrc::bad_member, v)};
  }
  return *d;
}

Decoded<bool> Decoder::bool_of(const Value& v) const {
  const bool* b = std::get_if<bool>(&v.data);
  if (b == nullptr) {
    return std::unexpected{fault(ParseErrc::bad_member, v)};
  }
  return *b;
}

Decoded<core::StationText> Decoder::text_of(const Value& v) const {
  return string_of(v).and_then(
      [&](std::string_view s) -> Decoded<core::StationText> {
        auto t = core::StationText::make(std::string{s});
        if (not t) {
          return std::unexpected{fault(ParseErrc::bad_member, v)};
        }
        return *std::move(t);
      });
}

// An optional text member: absent is empty text.
Decoded<core::StationText> Decoder::optional_text(const Value& object,
                                                  std::string_view name) const {
  const Value* v = member(object, name);
  if (v == nullptr) {
    return core::StationText{};
  }
  return text_of(*v);
}

Decoded<std::chrono::sys_days> Decoder::date_of(const Value& v) const {
  return string_of(v).and_then(
      [&](std::string_view s) -> Decoded<std::chrono::sys_days> {
        const auto day = json_text::parse_date(s);
        if (not day) {
          return std::unexpected{fault(ParseErrc::bad_date, v)};
        }
        return *day;
      });
}

Decoded<core::Time> Decoder::timestamp_of(const Value& v) const {
  return string_of(v).and_then([&](std::string_view s) -> Decoded<core::Time> {
    const auto t = json_text::parse_timestamp(s);
    if (not t) {
      return std::unexpected{fault(ParseErrc::bad_date, v)};
    }
    return *t;
  });
}

// `first` and `last` of an object, either absent.
Decoded<core::ValidRange> Decoder::validity_of(const Value& object) const {
  std::optional<std::chrono::sys_days> first;
  std::optional<std::chrono::sys_days> last;
  if (const Value* v = member(object, "first")) {
    auto day = date_of(*v);
    if (not day) {
      return std::unexpected{std::move(day).error()};
    }
    first = *day;
  }
  const Value* last_value = member(object, "last");
  if (last_value != nullptr) {
    auto day = date_of(*last_value);
    if (not day) {
      return std::unexpected{std::move(day).error()};
    }
    last = *day;
  }
  const auto range = core::ValidRange::make({.first = first, .last = last});
  if (not range) {
    return std::unexpected{fault(ParseErrc::out_of_range, *last_value)};
  }
  return *range;
}

// `sublocation`: absent is the main sensor; present, a Sublocation.
Decoded<std::optional<core::usgs::Sublocation>> Decoder::sublocation_of(
    const Value& row) const {
  const Value* v = member(row, "sublocation");
  if (v == nullptr) {
    return std::optional<core::usgs::Sublocation>{};
  }
  const auto s = string_of(*v);
  if (not s) {
    return std::unexpected{s.error()};
  }
  auto made = core::usgs::Sublocation::make(std::string{*s});
  if (not made) {  // empty: write no member instead
    return std::unexpected{fault(ParseErrc::bad_member, *v)};
  }
  return std::optional{*std::move(made)};
}

// `unit`: absent is none; present, text parse_unit reads.
Decoded<std::optional<core::Unit>> Decoder::unit_of(const Value& row) const {
  const Value* v = member(row, "unit");
  if (v == nullptr) {
    return std::optional<core::Unit>{};
  }
  const auto s = string_of(*v);
  if (not s) {
    return std::unexpected{s.error()};
  }
  auto unit = core::parse_unit(*s);
  if (not unit) {  // blank text: write no member instead
    return std::unexpected{fault(ParseErrc::bad_member, *v)};
  }
  return unit;
}

Decoded<core::usgs::SeriesInfo> Decoder::usgs_series_of(const Value& row,
                                                        std::string_view path) {
  if (auto o = object_of(row); not o) {
    return std::unexpected{std::move(o).error()};
  }
  note_unknown(row, usgs_series_keep, path);
  auto id = code_of<core::usgs::TimeSeriesId>(row, "id");
  if (not id) {
    return std::unexpected{std::move(id).error()};
  }
  auto parameter = code_of<core::usgs::ParameterCode>(row, "parameter");
  if (not parameter) {
    return std::unexpected{std::move(parameter).error()};
  }
  auto statistic = code_of<core::usgs::StatisticId>(row, "statistic");
  if (not statistic) {
    return std::unexpected{std::move(statistic).error()};
  }
  auto sublocation = sublocation_of(row);
  if (not sublocation) {
    return std::unexpected{std::move(sublocation).error()};
  }
  auto name = optional_text(row, "parameter_name");
  if (not name) {
    return std::unexpected{std::move(name).error()};
  }
  auto description = optional_text(row, "description");
  if (not description) {
    return std::unexpected{std::move(description).error()};
  }
  bool primary = false;
  if (const Value* v = member(row, "primary")) {
    auto b = bool_of(*v);
    if (not b) {
      return std::unexpected{std::move(b).error()};
    }
    primary = *b;
  }
  auto unit = unit_of(row);
  if (not unit) {
    return std::unexpected{std::move(unit).error()};
  }
  auto validity = validity_of(row);
  if (not validity) {
    return std::unexpected{std::move(validity).error()};
  }
  return core::usgs::SeriesInfo{
      .id = *id,
      .parameter = *parameter,
      .statistic = *statistic,
      .parameter_name = std::string{name->view()},
      .primary = primary,
      .unit = *std::move(unit),
      .validity = *validity,
      .sublocation = *std::move(sublocation),
      .description = std::string{description->view()}};
}

// ---- the version
// -----------------------------------------------------------

std::optional<Version> parse_version(std::string_view text) {
  const auto number = [](std::string_view digits) -> std::optional<unsigned> {
    if (digits.empty() or digits.size() > core::ascii::max_decimal_digits or
        (digits.size() > 1 and digits.front() == '0') or
        not std::ranges::all_of(digits, core::ascii::is_digit)) {
      return std::nullopt;
    }
    return static_cast<unsigned>(core::ascii::decode_decimal(digits));
  };
  const std::size_t dot = text.find('.');
  if (dot == std::string_view::npos) {
    return std::nullopt;
  }
  const auto major = number(text.substr(0, dot));
  const auto minor = number(text.substr(dot + 1));
  if (not major or not minor) {
    return std::nullopt;
  }
  return Version{.major = *major, .minor = *minor};
}

std::expected<Version, Error> identify(const Value& root,
                                       std::string_view format,
                                       unsigned major) {
  const Value* named = member(root, "format");
  const std::string* format_text =
      named == nullptr ? nullptr : as_string(*named);
  if (format_text == nullptr or *format_text != format) {
    return fail(format_error(
        FormatErrc::not_this_format,
        format_text == nullptr ? std::string{} : subject_of(*format_text)));
  }
  const Value* version = member(root, "version");
  const std::string* version_text =
      version == nullptr ? nullptr : as_string(*version);
  if (version_text == nullptr) {
    return fail(format_error(FormatErrc::bad_version, ""));
  }
  const auto parsed = parse_version(*version_text);
  if (not parsed) {
    return fail(
        format_error(FormatErrc::bad_version, subject_of(*version_text)));
  }
  if (parsed->major != major) {
    return fail(format_error(FormatErrc::unsupported_version,
                             subject_of(*version_text)));
  }
  return *parsed;
}

}  // namespace mov::io::detail::json
