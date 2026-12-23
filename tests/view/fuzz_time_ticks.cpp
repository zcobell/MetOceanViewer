// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: ZoneOffsets and time_ticks (docs/chart-design.md
// section 5.5). The input is a flag byte, the window's begin (int64) and
// width (uint64) in ms, extent and spacing (doubles), an interval count
// (uint16), an initial offset (int32, s), then transitions of 8 bytes: the
// seconds since the last one (uint32) and an offset (int32).
//
// Flag 1 aims the window: it starts within 1890-2050, on a minute, is up to
// 200 years wide, and the spacing gives 0 to 100 intervals. Flag 2 aims the
// transitions: up to 400 days apart, within +-26 h; flag 4 rounds them to
// 15 minutes, as nearly all real ones are.
//
// make must refuse exactly the tables its header says; instants and
// first_instant must agree with a scan of every period; a table cut in two
// overlapping parts must merge back, and must not merge with one that
// differs there; time_ticks must hold its documented properties for every
// window, and give exactly the step's ticks for one inside the calendar.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/view/tick_space.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/zone_offsets.hpp"
#include "time_ticks_support.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

namespace core = mov::core;
namespace view = mov::view;
using std::chrono::milliseconds;
using std::chrono::seconds;

constexpr std::int64_t ms_per_minute = 60'000;
constexpr std::int64_t ms_per_day = 1440 * ms_per_minute;
constexpr std::int64_t limit = std::numeric_limits<std::int64_t>::max();
constexpr int max_offset_s = 26 * 3600;
// The scans cost transitions x days, so they take small tables and windows.
constexpr std::size_t max_scanned_transitions = 64;
constexpr std::int64_t max_scanned_days = 3000;

void require(bool condition) {
  if (not condition) {
    std::abort();
  }
}

void require_none(std::optional<std::string_view> violation) {
  if (violation) {
    std::fputs(std::string{*violation}.append("\n").c_str(), stderr);
    std::abort();
  }
}

// The input's fields, in order; zeros past its end.
class Fields {
 public:
  Fields(const std::uint8_t* data, std::size_t size)
      : data_{data}, size_{size} {}

  template <class T>
  T next() {
    T value{};
    if (left() >= sizeof value) {
      std::memcpy(&value, data_ + at_, sizeof value);
      at_ += sizeof value;
    } else {
      at_ = size_;
    }
    return value;
  }
  [[nodiscard]] std::size_t left() const { return size_ - at_; }

 private:
  const std::uint8_t* data_;
  std::size_t size_;
  std::size_t at_ = 0;
};

struct Input {
  core::TimeRange window;
  view::TickSpace space;
  view::ClockSetting initial;
  std::vector<view::Transition> transitions;
};

// t + ms, saturated.
core::Time later(core::Time t, std::uint64_t ms) {
  const std::int64_t base = t.time_since_epoch().count();
  const auto room =
      static_cast<std::uint64_t>(limit) - static_cast<std::uint64_t>(base);
  return ms >= room ? core::Time::max()
                    : core::Time{milliseconds{static_cast<std::int64_t>(
                          static_cast<std::uint64_t>(base) + ms)}};
}

// A setting named after its offset, so that two of them are equal when
// their offsets are.
view::ClockSetting setting(std::int64_t offset_s) {
  return {.offset = seconds{offset_s},
          .abbreviation = std::to_string(offset_s)};
}

std::int64_t offset_from(std::int32_t raw, unsigned flags) {
  if ((flags & 2U) == 0) {
    return raw;
  }
  const std::int64_t aimed = raw % (max_offset_s + 1);
  return (flags & 4U) == 0 ? aimed : aimed / 900 * 900;
}

core::TimeRange window_from(std::int64_t begin, std::uint64_t width,
                            unsigned flags) {
  if ((flags & 1U) != 0) {
    constexpr std::int64_t days_1890 = -29'219;
    begin = (days_1890 * ms_per_day) +
            (std::abs(begin % (160 * 365 * 1440)) * ms_per_minute);
    width %= static_cast<std::uint64_t>(200 * 365 * ms_per_day);
  }
  const core::Time from{milliseconds{std::min(begin, limit - 1)}};
  return *core::TimeRange::make(from,
                                later(from, std::max<std::uint64_t>(width, 1)));
}

Input input_from(Fields fields) {
  const unsigned flags = fields.next<std::uint8_t>();
  const auto begin = fields.next<std::int64_t>();
  const auto width = fields.next<std::uint64_t>();
  const core::TimeRange window = window_from(begin, width, flags);
  view::TickSpace space{};
  space.extent_px = fields.next<double>();
  space.min_spacing_px = fields.next<double>();
  const auto intervals = fields.next<std::uint16_t>();
  if ((flags & 1U) != 0) {
    space.extent_px = 1000.0;
    space.min_spacing_px = 1000.0 / ((intervals % 101) + 0.5);
  }
  Input in{.window = window,
           .space = space,
           .initial = setting(offset_from(fields.next<std::int32_t>(), flags)),
           .transitions = {}};
  core::Time at = window.begin();
  while (fields.left() >= 8) {
    std::uint64_t step_s = fields.next<std::uint32_t>();
    if ((flags & 2U) != 0) {
      step_s %= std::uint64_t{400} * 86'400;
    }
    if ((flags & 4U) != 0) {
      step_s = std::max<std::uint64_t>(step_s / 900 * 900, 900);
    }
    at = later(at, step_s * 1000);
    if ((flags & 2U) != 0 and at > window.end()) {
      break;
    }
    in.transitions.push_back(
        {.at = at,
         .clock = setting(offset_from(fields.next<std::int32_t>(), flags))});
  }
  return in;
}

// Whether make must accept the table, by its header.
bool acceptable(const Input& in) {
  const auto in_range = [](const view::ClockSetting& c) {
    return std::abs(c.offset.count()) <= max_offset_s;
  };
  return in_range(in.initial) and
         in.transitions.size() <= view::max_zone_transitions and
         std::ranges::all_of(in.transitions,
                             [&](const view::Transition& t) {
                               return in_range(t.clock) and
                                      in.window.begin() <= t.at and
                                      t.at <= in.window.end();
                             }) and
         std::ranges::adjacent_find(
             in.transitions, std::ranges::greater_equal{},
             &view::Transition::at) == in.transitions.end();
}

// The table's part over [begin, end).
view::ZoneOffsets part_of(const view::ZoneOffsets& zone, core::Time begin,
                          core::Time end) {
  std::vector<view::Transition> inside;
  std::ranges::copy_if(
      zone.transitions(), std::back_inserter(inside),
      [&](const view::Transition& t) { return begin < t.at and t.at < end; });
  auto part = view::ZoneOffsets::make(*core::TimeRange::make(begin, end),
                                      zone.clock_at(begin), std::move(inside));
  require(part.has_value());
  return *std::move(part);
}

void check_merge(const view::ZoneOffsets& zone) {
  const core::TimeRange all = zone.covers();
  const auto width =
      static_cast<std::uint64_t>(all.end().time_since_epoch().count()) -
      static_cast<std::uint64_t>(all.begin().time_since_epoch().count());
  if (width < 4) {
    return;
  }
  const core::Time a = later(all.begin(), width / 4);
  const core::Time b = later(all.begin(), width / 2);
  const auto first = part_of(zone, all.begin(), b);
  const auto second = part_of(zone, a, all.end());
  require(first.merge(second) == zone and second.merge(first) == zone);
  require(zone.merge(first) == zone and first.merge(zone) == zone);
  require(part_of(zone, all.begin(), a).merge(part_of(zone, a, b)) ==
          std::unexpected{view::ZoneMergeError::disjoint});
  // The same clocks but for one setting, somewhere in the overlap.
  view::ClockSetting other = second.clock_at(a);
  other.abbreviation += "?";
  const auto odd = view::ZoneOffsets::make(second.covers(), other, {});
  require(odd.has_value() and
          first.merge(*odd) == std::unexpected{view::ZoneMergeError::conflict});
}

bool scannable(core::Time t) {
  return std::abs(t.time_since_epoch().count() / 2) <
         mov::test::view::scan_limit_ms / 4;
}

void check_conversions(const view::ZoneOffsets& zone) {
  const auto periods = mov::test::view::scan_periods(zone);
  for (const view::Transition& t : zone.transitions()) {
    if (not scannable(t.at)) {
      continue;
    }
    const view::LocalTime after = zone.local(t.at);
    const view::LocalTime before =
        zone.local(t.at - milliseconds{1}) + milliseconds{1};
    for (const view::LocalTime l :
         {after, after - milliseconds{1}, before, before - milliseconds{1},
          after + ((before - after) / 2)}) {
      require_none(mov::test::view::instants_violation(zone, periods, l));
      const auto day = std::chrono::floor<std::chrono::days>(l);
      require(zone.first_instant(day) ==
              mov::test::view::scan_first_instant(periods, day));
    }
  }
}

void check_ticks(core::TimeRange window, view::TickSpace space,
                 const view::ZoneOffsets& zone) {
  const view::TimeTicks ticks = view::time_ticks(window, space, zone);
  require_none(mov::test::view::shape_violation(window, space, zone, ticks));
  constexpr core::Time first{milliseconds{-2'000'000 * ms_per_day}};
  constexpr core::Time last{milliseconds{2'000'000 * ms_per_day}};
  if (first < window.begin() and window.end() < last and
      window.end() - window.begin() <
          milliseconds{max_scanned_days * ms_per_day} and
      zone.transitions().size() <= max_scanned_transitions) {
    require_none(mov::test::view::ticks_violation(window, space, zone, ticks));
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  Input in = input_from(Fields{data, size});
  const bool good = acceptable(in);
  const auto zone = view::ZoneOffsets::make(in.window, std::move(in.initial),
                                            std::move(in.transitions));
  require(zone.has_value() == good);
  check_ticks(in.window, in.space, view::ZoneOffsets::utc());
  if (not zone) {
    return 0;
  }
  check_merge(*zone);
  if (zone->transitions().size() <= max_scanned_transitions) {
    check_conversions(*zone);
  }
  check_ticks(in.window, in.space, *zone);
  return 0;
}
