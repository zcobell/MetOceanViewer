// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the provider spec tests share: times, ids and the request bodies they
// answer from (tests/fixtures/io/, provenance.txt there).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/warning.hpp"

namespace mov::fetch::test {

/// The UTC instant of a civil date and time (milliseconds: MSVC's chrono
/// minutes and days have a 32-bit rep).
[[nodiscard]] inline core::Time at(int y, unsigned mo, unsigned d,
                                   unsigned h = 0, unsigned mi = 0) {
  const std::chrono::sys_days day{std::chrono::year{y} /
                                  std::chrono::month{mo} / std::chrono::day{d}};
  constexpr long long ms_per_minute = 60'000;
  constexpr long long ms_per_hour = 3'600'000;
  return core::Time{std::chrono::milliseconds{
      std::chrono::duration_cast<std::chrono::milliseconds>(
          day.time_since_epoch())
          .count() +
      (static_cast<long long>(h) * ms_per_hour) +
      (static_cast<long long>(mi) * ms_per_minute)}};
}

[[nodiscard]] inline core::TimeRange span(core::Time a, core::Time b) {
  auto r = core::TimeRange::make(a, b);
  REQUIRE(r);
  return *r;
}

template <class P>
[[nodiscard]] core::StationId<P> station(std::string_view id) {
  auto s = core::StationId<P>::make(std::string{id});
  REQUIRE(s);
  return *s;
}

/// Lenient options.
[[nodiscard]] inline Options lenient() {
  Options o;
  o.strictness = Strictness::lenient;
  return o;
}

/// How many fetch warnings of type W the trail holds.
template <class W>
[[nodiscard]] std::size_t count_fetch(const std::vector<Warning>& warnings) {
  std::size_t n = 0;
  for (const Warning& w : warnings) {
    if (const auto* f = std::get_if<FetchWarning>(&w)) {
      n += std::holds_alternative<W>(*f) ? 1U : 0U;
    }
  }
  return n;
}

/// The io warnings of a code, summed by count.
[[nodiscard]] inline std::size_t count_io(const std::vector<Warning>& warnings,
                                          io::WarningCode code) {
  std::size_t n = 0;
  for (const Warning& w : warnings) {
    if (const auto* i = std::get_if<io::Warning>(&w)) {
      n += i->code == code ? i->count : 0U;
    }
  }
  return n;
}

/// The query value of `name` in an unencoded URL, or "".
[[nodiscard]] inline std::string query_value(std::string_view url,
                                             std::string_view name) {
  const std::string key = std::string{name} + "=";
  for (std::size_t at = url.find('?'); at != std::string_view::npos;) {
    const std::size_t start = at + 1;
    if (url.substr(start).starts_with(key)) {
      const std::size_t end = url.find('&', start);
      return std::string{
          url.substr(start + key.size(), end == std::string_view::npos
                                             ? std::string_view::npos
                                             : end - start - key.size())};
    }
    at = url.find('&', start);
  }
  return {};
}

}  // namespace mov::fetch::test
