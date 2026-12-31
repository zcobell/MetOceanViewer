// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/peak_against.hpp"

#include <algorithm>
#include <chrono>
#include <optional>

#include "mov/core/meta.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/view/series_display.hpp"

namespace mov::view {

namespace {

/// Why the values of `a` and `b` do not compare; nullopt where they do. A
/// predicted level is compared with an observed one in the observed one's
/// place, whichever of the two it is here.
[[nodiscard]] std::optional<core::ComparisonErrc> why_not_compared(
    const core::SeriesMeta& a, const core::SeriesMeta& b) {
  const auto one = core::comparable(a, b);
  const auto other = core::comparable(b, a);
  if (one or other) {
    return std::nullopt;
  }
  return one.error() == core::ComparisonErrc::quantities_differ ? other.error()
                                                                : one.error();
}

[[nodiscard]] std::chrono::milliseconds step_of(const ShownSeries& series) {
  return series.plot().step().value_or(core::Time::duration::zero());
}

}  // namespace

std::optional<PeakAgainst> peak_against(
    const ShownSeries& series, const ShownSeries& other,
    const std::optional<core::TimeRange>& within) {
  const std::optional<core::Extreme> peak = peak_of(series, within);
  const std::optional<core::Extreme> against = peak_of(other, within);
  if (not peak or not against or is_difference(series.role()) or
      is_difference(other.role())) {
    return std::nullopt;
  }
  const core::SeriesMeta& meta = series.series().meta();
  const core::SeriesMeta& other_meta = other.series().meta();
  const auto fault = why_not_compared(meta, other_meta);
  if (fault == core::ComparisonErrc::quantities_differ) {
    return std::nullopt;
  }
  return PeakAgainst{.higher = not fault and meta.unit() == other_meta.unit()
                                   ? std::optional{peak->value - against->value}
                                   : std::nullopt,
                     .later = peak->time - against->time,
                     .step = std::max(step_of(series), step_of(other))};
}

}  // namespace mov::view
