// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/time.hpp"

/// A display zone as data (docs/chart-design.md section 5.5, K4): view has
/// no time-zone database, so `app` reads the zone's transitions from
/// QTimeZone once, for the chart's span, and everything drawn per frame
/// asks this table.
namespace mov::view {

/// What a clock on the wall reads: a date and time of day in some zone.
/// Which instant it is takes a ZoneOffsets.
using LocalTime = std::chrono::local_time<std::chrono::milliseconds>;

/// How a zone's clocks are set for a while: `offset` east of UTC (local =
/// UTC + offset; seconds, as Africa/Monrovia was at -0:44:30 until 1972)
/// and the zone's abbreviation then ("CDT"). The abbreviation is only ever
/// shown and compared.
struct ClockSetting {
  std::chrono::seconds offset;
  std::string abbreviation;

  friend bool operator==(const ClockSetting&, const ClockSetting&) = default;
};

/// The clocks change to `clock` at `at`.
struct Transition {
  core::Time at;
  ClockSetting clock;

  friend bool operator==(const Transition&, const Transition&) = default;
};

/// The largest |offset| of a ClockSetting in a table. Real offsets stay
/// within 16 hours of UTC; 26 leaves room for any POSIX rule.
inline constexpr std::chrono::hours max_zone_offset{26};

/// The most transitions a table holds. A real zone has a few hundred over a
/// century and a half.
inline constexpr std::size_t max_zone_transitions = 100'000;

/// Why ZoneOffsets::make refused a table.
enum class ZoneError : std::uint8_t {
  unsorted,             ///< transition times do not strictly increase
  outside_span,         ///< a transition before the span or after its end
  offset_out_of_range,  ///< beyond +-max_zone_offset
  too_many,             ///< more than max_zone_transitions
};

/// Why two tables do not join (ZoneOffsets::merge).
enum class ZoneMergeError : std::uint8_t {
  disjoint,  ///< no instant is covered by both
  conflict,  ///< they differ where both cover: two zones, not one
  too_many,  ///< together more than max_zone_transitions
};

/// The one instant at which clocks read a local time.
struct Unique {
  core::Time at;
  friend constexpr bool operator==(Unique, Unique) = default;
};

/// Clocks never read the local time: they were set past it. `next_valid`
/// is the first instant at which they read a later one, which is the
/// transition itself (Time's last instant when there is none, within 26 h of
/// LocalTime's limit).
struct Nonexistent {
  core::Time next_valid;
  friend constexpr bool operator==(Nonexistent, Nonexistent) = default;
};

/// Clocks read the local time more than once, first at `earlier` and last
/// at `later` (earlier < later). No real zone reads one three times.
struct Ambiguous {
  core::Time earlier;
  core::Time later;
  friend constexpr bool operator==(Ambiguous, Ambiguous) = default;
};

using LocalInstants = std::variant<Unique, Nonexistent, Ambiguous>;

/// One zone's clock settings over a span of time: the setting at its start
/// and the transitions inside it, strictly increasing, each a change (a
/// transition to the setting already in force is dropped, so two tables
/// that say the same compare equal). Never empty.
///
/// The table knows the zone only over covers(). Every function is total:
/// before the span the first setting holds and after it the last, which is
/// a guess there, so `app` builds the table for the whole chart span.
///
/// Local times saturate at LocalTime's limits, 292 million years out.
class ZoneOffsets {
 public:
  /// `initial` is in force at covered.begin(). A transition exactly there
  /// replaces it, and one exactly at covered.end() is dropped (the span is
  /// half-open): QTimeZone::transitions(from, to) returns both.
  [[nodiscard]] static std::expected<ZoneOffsets, ZoneError> make(
      core::TimeRange covered, ClockSetting initial,
      std::vector<Transition> transitions);

  /// UTC, over all time.
  [[nodiscard]] static ZoneOffsets utc();

  [[nodiscard]] core::TimeRange covers() const noexcept { return covered_; }

  /// The changes inside covers(), in order.
  [[nodiscard]] std::span<const Transition> transitions() const noexcept {
    return transitions_;
  }

  /// The setting in force at `t`.
  [[nodiscard]] const ClockSetting& clock_at(core::Time t) const noexcept;

  /// What clocks read at `t`.
  [[nodiscard]] LocalTime local(core::Time t) const noexcept;

  /// When clocks read `l`.
  [[nodiscard]] LocalInstants instants(LocalTime l) const noexcept;

  /// The first instant of a local day: its midnight, or the first time that
  /// exists after it (America/Santiago springs forward at midnight).
  /// nullopt for a day clocks never show (2011-12-30 in Pacific/Apia).
  [[nodiscard]] std::optional<core::Time> first_instant(
      std::chrono::local_days day) const noexcept;

  /// One table over both spans, for the members of a compare chart, which
  /// share the display zone but not the samples' extent. The spans must
  /// overlap and the tables agree there on every offset, transition and
  /// abbreviation. Stations shown in two zones therefore do not merge; two
  /// zones that agree over the whole overlap cannot be told apart, so the
  /// caller merges tables of one zone only. Commutative.
  [[nodiscard]] std::expected<ZoneOffsets, ZoneMergeError> merge(
      const ZoneOffsets& other) const;

  friend bool operator==(const ZoneOffsets&, const ZoneOffsets&) = default;

 private:
  ZoneOffsets(core::TimeRange covered, ClockSetting initial,
              std::vector<Transition> transitions) noexcept
      : covered_{covered},
        initial_{std::move(initial)},
        transitions_{std::move(transitions)} {}

  /// Periods are the stretches between transitions, numbered from 0:
  /// period i starts at transition i - 1. This is the one holding `t`.
  [[nodiscard]] std::size_t period_at(core::Time t) const noexcept;
  [[nodiscard]] const ClockSetting& clock_of(std::size_t period) const noexcept;

  /// The periods with an instant whose local time is in [from, to], and
  /// perhaps some around them.
  [[nodiscard]] std::ranges::iota_view<std::size_t, std::size_t> periods_near(
      LocalTime from, LocalTime to) const noexcept;

  /// The first instant whose local time is in [from, to]: in one period, and
  /// in all of them.
  [[nodiscard]] std::optional<core::Time> reading_in(
      std::size_t period, LocalTime from, LocalTime to) const noexcept;
  [[nodiscard]] std::optional<core::Time> first_reading(
      LocalTime from, LocalTime to) const noexcept;

  core::TimeRange covered_;
  ClockSetting initial_;
  std::vector<Transition> transitions_;
};

}  // namespace mov::view
