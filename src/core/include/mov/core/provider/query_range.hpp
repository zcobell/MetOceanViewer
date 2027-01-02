// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <expected>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"

/// When a query asks for data.
namespace mov::core {

/// The latest `span` before now: the range ends at now floored to the
/// minute (the Range field's presets).
struct Latest {
  WindowSpan span;
  friend constexpr bool operator==(Latest, Latest) = default;
};

/// A fixed range (the Range field's Custom).
struct Between {
  TimeRange range;
  friend constexpr bool operator==(const Between&, const Between&) = default;
};

using QueryRange = std::variant<Latest, Between>;

/// A Latest range that does not fit a Time: now floored to the minute, or
/// that less the span, beyond +-max_abs_time_ms.
struct RangeOutOfBounds {
  friend constexpr bool operator==(RangeOutOfBounds,
                                   RangeOutOfBounds) = default;
};

/// The instants a query range covers at `now`. Between ignores `now`.
// std::visit throws only on a valueless variant.
// NOLINTNEXTLINE(bugprone-exception-escape)
[[nodiscard]] constexpr std::expected<TimeRange, RangeOutOfBounds> range_at(
    const QueryRange& range, Time now) noexcept {
  using Out = std::expected<TimeRange, RangeOutOfBounds>;
  return std::visit(
      Overloaded{
          [now](const Latest& latest) -> Out {
            constexpr std::int64_t ms_per_minute = 60'000;
            const auto floored =
                detail::floor_to(now.time_since_epoch().count(), ms_per_minute);
            if (not floored) {
              return std::unexpected{RangeOutOfBounds{}};
            }
            const auto end = detail::offset_time(Time{}, *floored);
            if (not end) {
              return std::unexpected{RangeOutOfBounds{}};
            }
            // span >= 1 ms, so its negation cannot overflow.
            const auto begin =
                detail::offset_time(*end, -latest.span.duration().count());
            if (not begin) {
              return std::unexpected{RangeOutOfBounds{}};
            }
            return *TimeRange::make(*begin, *end);  // begin < end: span >= 1
          },
          [](const Between& between) -> Out { return between.range; }},
      range);
}

/// Instants that a query range was not.
struct OtherInstants {
  friend constexpr bool operator==(OtherInstants, OtherInstants) = default;
};

/// A query range with the instants that it was when it was asked: a Between is
/// its own, and a Latest was as long as its span. When that was is not checked.
class ResolvedRange {
 public:
  [[nodiscard]] static constexpr std::expected<ResolvedRange, OtherInstants>
  make(const QueryRange& range, const TimeRange& at) {
    const bool agree = std::visit(
        Overloaded{
            [&at](const Latest& latest) {
              // A span is positive, and unsigned nothing overflows.
              return detail::positive_distance(
                         at.begin().time_since_epoch().count(),
                         at.end().time_since_epoch().count()) ==
                     static_cast<std::uint64_t>(latest.span.duration().count());
            },
            [&at](const Between& between) { return between.range == at; }},
        range);
    if (not agree) {
      return std::unexpected{OtherInstants{}};
    }
    return ResolvedRange{range, at};
  }

  [[nodiscard]] constexpr const QueryRange& range() const& noexcept {
    return range_;
  }
  [[nodiscard]] constexpr const TimeRange& at() const& noexcept { return at_; }

  friend constexpr bool operator==(const ResolvedRange&,
                                   const ResolvedRange&) = default;

 private:
  constexpr ResolvedRange(const QueryRange& range, const TimeRange& at) noexcept
      : range_{range}, at_{at} {}

  QueryRange range_;
  TimeRange at_;
};

}  // namespace mov::core
