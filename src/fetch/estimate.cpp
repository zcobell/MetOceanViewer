// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/fetch/estimate.hpp"

#include <chrono>
#include <cstdint>
#include <variant>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"

namespace mov::fetch {

namespace {

namespace cc = core::coops;
using std::chrono::minutes;

/// ceil(length of `range` / `cadence`), the samples of one column.
std::uint64_t samples_over(core::TimeRange range, minutes cadence) noexcept {
  // end > begin, so the unsigned difference is the length (no overflow).
  const auto length =
      static_cast<std::uint64_t>(range.end().time_since_epoch().count()) -
      static_cast<std::uint64_t>(range.begin().time_since_epoch().count());
  const auto step = static_cast<std::uint64_t>(
      std::chrono::duration_cast<core::Time::duration>(cadence).count());
  return ((length - 1) / step) + 1;
}

/// The columns a CO-OPS product fetches.
std::uint64_t columns_of(const cc::Product& product) noexcept {
  switch (cc::shape(product)) {
    case cc::Shape::observed_vs_predicted:
      return 2;
    case cc::Shape::wind:
      return 3;
    case cc::Shape::series:
      break;
  }
  return 1;
}

constexpr std::uint64_t ndbc_columns = 14;
constexpr minutes ndbc_cadence{10};
constexpr minutes usgs_cadence{1};

}  // namespace

std::uint64_t estimated_samples(const core::coops::Request& request) noexcept {
  return saturating_multiply(
      samples_over(request.range, cc::cadence(request.product)),
      columns_of(request.product));
}

std::uint64_t estimated_samples(const core::usgs::Request& request) noexcept {
  // get_if, not visit: a visit may throw (valueless_by_exception).
  if (const auto* daily = std::get_if<core::usgs::Daily>(&request)) {
    return static_cast<std::uint64_t>(daily->days.size().count());
  }
  const auto* continuous = std::get_if<core::usgs::Continuous>(&request);
  return continuous != nullptr ? samples_over(continuous->range, usgs_cadence)
                               : 0;
}

std::uint64_t estimated_samples(const core::ndbc::StdMet& request) noexcept {
  return saturating_multiply(samples_over(request.range, ndbc_cadence),
                             ndbc_columns);
}

}  // namespace mov::fetch
