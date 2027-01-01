// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/zone_offsets.hpp"

#include <QChar>
#include <QDateTime>
#include <QString>
#include <QTimeZone>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {
namespace {

using core::Time;

/// A longer span is not asked for its transitions: with the usual two a
/// year it has more than a table holds, and Qt would first list them all.
constexpr std::chrono::years longest_listed{view::max_zone_transitions / 2};

[[nodiscard]] QDateTime to_qt(Time t) {
  return QDateTime::fromMSecsSinceEpoch(t.time_since_epoch().count(),
                                        QTimeZone::utc());
}

[[nodiscard]] Time from_qt(const QDateTime& t) {
  return Time{Time::duration{t.toMSecsSinceEpoch()}};
}

/// `span` and zone_margin either side, as far as Time goes.
[[nodiscard]] core::TimeRange widened(core::TimeRange span) {
  constexpr Time::duration margin = zone_margin;
  const Time begin =
      span.begin() < Time::min() + margin ? Time::min() : span.begin() - margin;
  const Time end =
      span.end() > Time::max() - margin ? Time::max() : span.end() + margin;
  // Not before the span's own ends, so in order.
  return *core::TimeRange::make(begin, end);
}

/// Whether `text` is an abbreviation as the tz database has them: three to six
/// letters. Not an offset in any spelling ("-03", "GMT+5:30"), and not a
/// name written out ("Moscow Standard Time").
[[nodiscard]] bool is_abbreviation(const QString& text) {
  constexpr qsizetype shortest = 3;
  constexpr qsizetype longest = 6;
  return shortest <= text.size() and text.size() <= longest and
         std::ranges::all_of(
             text, [](QChar c) { return c.unicode() < 0x80 and c.isLetter(); });
}

[[nodiscard]] view::ClockSetting setting(const QTimeZone::OffsetData& data) {
  const std::chrono::seconds offset{data.offsetFromUtc};
  return {.offset = offset,
          .abbreviation = clock_name(data.abbreviation, offset)};
}

[[nodiscard]] std::vector<view::Transition> transitions(
    const QTimeZone& zone, core::TimeRange covered) {
  // Unsigned: the difference of any two times fits.
  const auto length =
      static_cast<std::uint64_t>(covered.end().time_since_epoch().count()) -
      static_cast<std::uint64_t>(covered.begin().time_since_epoch().count());
  if (not zone.hasTransitions() or
      length >
          static_cast<std::uint64_t>(Time::duration{longest_listed}.count())) {
    return {};
  }
  return core::to_vector(
      zone.transitions(to_qt(covered.begin()), to_qt(covered.end())) |
      std::views::transform([](const QTimeZone::OffsetData& data) {
        return view::Transition{.at = from_qt(data.atUtc),
                                .clock = setting(data)};
      }));
}

}  // namespace

view::ZoneOffsets zone_offsets(const QTimeZone& zone, core::TimeRange span) {
  if (not zone.isValid()) {
    return view::ZoneOffsets::utc();
  }
  const core::TimeRange covered = widened(span);
  const view::ClockSetting initial =
      setting(zone.offsetData(to_qt(covered.begin())));
  // Refused when there are too many transitions, or by a platform whose list
  // is out of order: the setting at the start then, or UTC if the platform
  // does not know even that one.
  return view::ZoneOffsets::make(covered, initial, transitions(zone, covered))
      .or_else([&](view::ZoneError) {
        return view::ZoneOffsets::make(covered, initial, {});
      })
      .value_or(view::ZoneOffsets::utc());
}

std::string clock_name(const QString& given, std::chrono::seconds offset) {
  return is_abbreviation(given) ? given.toStdString() : offset_name(offset);
}

QString clock_name(const QDateTime& at) {
  return QString::fromStdString(clock_name(
      at.timeZoneAbbreviation(), std::chrono::seconds{at.offsetFromUtc()}));
}

std::string offset_name(std::chrono::seconds offset) {
  if (offset == std::chrono::seconds::zero()) {
    return "UTC";
  }
  const std::chrono::hh_mm_ss clock{std::chrono::abs(offset)};
  // U+2212, a minus as wide as the plus.
  std::string name =
      std::format("UTC{}{:02}:{:02}", offset.count() < 0 ? "\u2212" : "+",
                  clock.hours().count(), clock.minutes().count());
  if (clock.seconds() != std::chrono::seconds::zero()) {
    name += std::format(":{:02}", clock.seconds().count());
  }
  return name;
}

}  // namespace mov::app
