// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Viewport (docs/chart-design.md section 5.4): zoom about an anchor,
// pan, reset and clamped_into, each keeping the window inside the span,
// with factors of 1e+-300, NaN and 0, a one-sample span and times at the
// limits. Runtime tests: zoom rounds doubles to milliseconds.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <random>
#include <string>

#include "mov/core/time.hpp"
#include "mov/test/time_range_strings.hpp"
#include "mov/view/viewport.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using Catch::Matchers::WithinAbs;
using Duration = core::Time::duration;

constexpr double infinity = std::numeric_limits<double>::infinity();
constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();

const core::Time t0{std::chrono::sys_days{std::chrono::year{2026} /
                                          std::chrono::September / 1}};
constexpr Duration day = 24h;

core::TimeRange range(core::Time begin, core::Time end) {
  const auto r = core::TimeRange::make(begin, end);
  REQUIRE(r.has_value());
  return *r;
}

// Thirty days of data, a six-minute step: a minimum of an hour.
view::Viewport month() {
  return view::Viewport::make(range(t0, t0 + (30 * day)), 6min);
}

Duration width(const view::Viewport& v) {
  return v.window().end() - v.window().begin();
}

// Every invariant a Viewport keeps.
void check_invariants(const view::Viewport& v) {
  CHECK(v.span().begin() <= v.window().begin());
  CHECK(v.window().end() <= v.span().end());
  CHECK(width(v) >= v.minimum_width());
  CHECK(v.minimum_width() <= v.span().end() - v.span().begin());
  CHECK(v.minimum_width() > Duration::zero());
  CHECK(v.span().begin().time_since_epoch().count() >= -core::max_abs_time_ms);
  CHECK(v.span().end().time_since_epoch().count() <= core::max_abs_time_ms);
}

// The laws the operations keep, for a viewport made (or last clamped)
// with `step`: clamped_into is the identity on unchanged content, reset is
// idempotent, a pan that does not reach an end is undone by its opposite,
// and time_at undoes fraction_of inside the window (to the millisecond
// while the width is below 2^50 ms, where the doubles round exactly).
void check_laws(const view::Viewport& v, std::optional<Duration> step,
                std::mt19937_64& random) {
  CHECK(v.clamped_into(v.span(), step) == v);
  CHECK(v.reset().reset() == v.reset());
  CHECK(v.reset().clamped_into(v.span(), step) == v.reset());
  const Duration room = std::min(v.window().begin() - v.span().begin(),
                                 v.span().end() - v.window().end());
  const Duration by{std::uniform_int_distribution<Duration::rep>{
      -room.count(), room.count()}(random)};
  CHECK(v.panned(by).panned(-by) == v);
  const Duration w = width(v);
  const core::Time t = v.window().begin() +
                       Duration{std::uniform_int_distribution<Duration::rep>{
                           0, w.count()}(random)};
  if (w < Duration{Duration::rep{1} << 50}) {
    CHECK(v.time_at(v.fraction_of(t)) == t);
  } else {
    CHECK(std::chrono::abs(v.time_at(v.fraction_of(t)) - t) <= 8ms);
  }
}

}  // namespace

TEST_CASE("a viewport starts at its whole span", "[view][viewport]") {
  const view::Viewport v = month();
  CHECK(v.window() == v.span());
  CHECK(v.at_full_span());
  CHECK(v.minimum_width() == 1h);
  check_invariants(v);
}

TEST_CASE("the minimum width is ten minutes or ten steps", "[view][viewport]") {
  const core::TimeRange span = range(t0, t0 + day);
  CHECK(view::Viewport::make(span, std::nullopt).minimum_width() == 10min);
  CHECK(view::Viewport::make(span, 1s).minimum_width() == 10min);
  CHECK(view::Viewport::make(span, 15min).minimum_width() == 150min);
  // A step that is not positive counts as none.
  CHECK(view::Viewport::make(span, 0ms).minimum_width() == 10min);
  CHECK(view::Viewport::make(span, -1h).minimum_width() == 10min);
  // Never more than the span.
  CHECK(view::Viewport::make(span, 6h).minimum_width() == day);
  CHECK(view::Viewport::make(span, Duration::max()).minimum_width() == day);
}

TEST_CASE("a one-sample chart is total", "[view][viewport]") {
  // K8's span of one sample: [t, t + 1 ms).
  const view::Viewport v = view::Viewport::make(range(t0, t0 + 1ms), 1h);
  CHECK(v.minimum_width() == 1ms);
  CHECK(v.zoomed(t0, 1e-300) == v);
  CHECK(v.zoomed(t0, 0.5) == v);
  CHECK(v.zoomed(t0, 1e300) == v);
  CHECK(v.panned(1h) == v);
  CHECK(v.panned_by_fraction(-3.0) == v);
  CHECK(v.reset() == v);
  CHECK(v.time_at(0.5) == t0 + 1ms);  // rounded half away from zero
  check_invariants(v);
}

TEST_CASE("a span is clamped into the exact-double times", "[view][viewport]") {
  const core::Time earliest{Duration{-core::max_abs_time_ms}};
  const core::Time latest{Duration{core::max_abs_time_ms}};
  const view::Viewport all = view::Viewport::make(
      range(core::Time{Duration::min()}, core::Time{Duration::max()}), 1h);
  CHECK(all.span() == range(earliest, latest));
  check_invariants(all);

  const view::Viewport late =
      view::Viewport::make(range(latest + 5ms, latest + 10ms), std::nullopt);
  CHECK(late.span() == range(latest - 1ms, latest));
  const view::Viewport early = view::Viewport::make(
      range(earliest - 10ms, earliest - 5ms), std::nullopt);
  CHECK(early.span() == range(earliest, earliest + 1ms));

  // Zooming and panning at the limits overflows nothing.
  check_invariants(all.zoomed(latest, 1e-300));
  check_invariants(all.zoomed(core::Time{Duration::min()}, 1e-6));
  check_invariants(all.zoomed(earliest, 0.5).panned(Duration::max()));
  check_invariants(all.zoomed(latest, 0.5).panned(Duration::min()));
  check_invariants(all.zoomed(latest, 0.5).panned_by_fraction(1e300));
  CHECK(std::isfinite(all.fraction_of(core::Time{Duration::max()})));
}

TEST_CASE("zoom keeps the anchor in its place", "[view][viewport]") {
  const view::Viewport v = month();
  const core::Time anchor = t0 + (10 * day);
  CHECK_THAT(v.fraction_of(anchor), WithinAbs(1.0 / 3.0, 1e-15));
  const view::Viewport in = v.zoomed(anchor, 0.5);
  CHECK(in.window() == range(t0 + (5 * day), t0 + (20 * day)));
  CHECK_THAT(in.fraction_of(anchor), WithinAbs(1.0 / 3.0, 1e-15));
  CHECK_FALSE(in.at_full_span());

  // And again, about an anchor off the window's thirds.
  const core::Time other = t0 + (7 * day) + 3h;
  const double before = in.fraction_of(other);
  const view::Viewport deeper = in.zoomed(other, 0.1);
  CHECK(width(deeper) == 36h);
  CHECK(std::abs(deeper.fraction_of(other) - before) < 1.0 / 36 / 3600 / 1000);
  check_invariants(deeper);

  // Zooming out by the inverse brings the width back, and the window to
  // within the millisecond the anchor's share rounds to.
  const view::Viewport back = deeper.zoomed(other, 10.0);
  CHECK(width(back) == width(in));
  CHECK(std::chrono::abs(back.window().begin() - in.window().begin()) <= 1ms);
}

TEST_CASE("zoom stops at the minimum width and the span", "[view][viewport]") {
  const view::Viewport v = month();
  const core::Time anchor = t0 + (10 * day);
  const view::Viewport closest = v.zoomed(anchor, 1e-300);
  CHECK(width(closest) == v.minimum_width());
  CHECK(closest.window().begin() <= anchor);
  CHECK(anchor <= closest.window().end());

  const view::Viewport out = closest.zoomed(anchor, 1e300);
  CHECK(out.at_full_span());
  CHECK(v.zoomed(anchor, 2.0).at_full_span());

  // The factor is clamped to a million each way before it is applied.
  const view::Viewport long_span = view::Viewport::make(
      range(t0, t0 + std::chrono::hours{2'000'000}), std::nullopt);
  const core::Time middle = long_span.time_at(0.5);
  CHECK(width(long_span.zoomed(middle, 1e-7)) == 2h);
  CHECK(long_span.zoomed(middle, 1e-7) == long_span.zoomed(middle, 1e-6));
  CHECK(long_span.zoomed(middle, 1e-300) == long_span.zoomed(middle, 1e-6));
  check_invariants(long_span.zoomed(middle, 1e-300));
}

TEST_CASE("small steps in and as many out end at the whole span",
          "[view][viewport]") {
  const core::Time anchor = t0 + (12 * day);
  view::Viewport v = month();
  for (int i = 0; i < 50; ++i) {
    v = v.zoomed(anchor, 0.97);
  }
  REQUIRE_FALSE(v.at_full_span());
  for (int i = 0; i < 50; ++i) {
    v = v.zoomed(anchor, 1.0 / 0.97);
  }
  CHECK(v.at_full_span());
  // Half in, and out to 0.99995 of the span.
  CHECK(month().zoomed(anchor, 0.5).zoomed(anchor, 1.9999).at_full_span());
  // The first of a pinch's steps in is taken, small as it is.
  CHECK_FALSE(month().zoomed(anchor, 0.99995).at_full_span());
}

TEST_CASE("a factor that is not finite and positive changes nothing",
          "[view][viewport]") {
  const view::Viewport v = month().zoomed(t0 + (10 * day), 0.5);
  for (const double factor :
       {not_a_number, infinity, -infinity, 0.0, -0.0, -1.0, -1e300}) {
    CAPTURE(factor);
    CHECK(v.zoomed(t0 + (12 * day), factor) == v);
  }
}

TEST_CASE("an anchor outside the window is taken at its edge",
          "[view][viewport]") {
  const view::Viewport v = month().zoomed(t0 + (10 * day), 0.5);  // 5d-20d
  const view::Viewport before = v.zoomed(t0 - (365 * day), 0.5);
  CHECK(before.window() == range(t0 + (5 * day), t0 + (12 * day) + 12h));
  const view::Viewport after = v.zoomed(core::Time{Duration::max()}, 0.5);
  CHECK(after.window() == range(t0 + (12 * day) + 12h, t0 + (20 * day)));
  check_invariants(v.zoomed(core::Time{Duration::min()}, 1e-300));
}

TEST_CASE("pan keeps the width and stops at the ends", "[view][viewport]") {
  const view::Viewport v = month().zoomed(t0 + (10 * day), 0.5);  // 5d-20d
  CHECK(v.panned(2 * day).window() == range(t0 + (7 * day), t0 + (22 * day)));
  CHECK(v.panned(-2 * day).window() == range(t0 + (3 * day), t0 + (18 * day)));
  CHECK(v.panned(100 * day).window() ==
        range(t0 + (15 * day), t0 + (30 * day)));
  CHECK(v.panned(-100 * day).window() == range(t0, t0 + (15 * day)));
  // Home and End.
  CHECK(v.panned(Duration::min()).window().begin() == t0);
  CHECK(v.panned(Duration::max()).window().end() == t0 + (30 * day));
  CHECK(v.panned(0ms) == v);
}

TEST_CASE("pan by a share of the window", "[view][viewport]") {
  const view::Viewport v = month().zoomed(t0 + (10 * day), 0.5);  // 5d-20d
  CHECK(v.panned_by_fraction(0.5).window() ==
        range(t0 + (12 * day) + 12h, t0 + (27 * day) + 12h));
  CHECK(v.panned_by_fraction(-0.2).window() ==
        range(t0 + (2 * day), t0 + (17 * day)));
  CHECK(v.panned_by_fraction(1e300).window().end() == t0 + (30 * day));
  CHECK(v.panned_by_fraction(-1e300).window().begin() == t0);
  for (const double fraction : {not_a_number, infinity, -infinity}) {
    CHECK(v.panned_by_fraction(fraction) == v);
  }
}

TEST_CASE("reset shows the whole span", "[view][viewport]") {
  const view::Viewport v = month().zoomed(t0 + (10 * day), 0.01).panned(1h);
  CHECK_FALSE(v.at_full_span());
  CHECK(v.reset() == month());
  CHECK(v.reset().at_full_span());
}

TEST_CASE("clamped_into follows new content", "[view][viewport]") {
  const view::Viewport full = month();
  const view::Viewport zoomed = full.zoomed(t0 + (10 * day), 0.5);  // 5d-20d

  // At full span the window follows a grown span.
  const core::TimeRange grown = range(t0, t0 + (40 * day));
  CHECK(full.clamped_into(grown, 6min) == view::Viewport::make(grown, 6min));

  // A narrower window is kept.
  CHECK(zoomed.clamped_into(grown, 6min).window() == zoomed.window());
  CHECK(zoomed.clamped_into(grown, 6min).span() == grown);

  // Moved inside a span that no longer holds it.
  const core::TimeRange later = range(t0 + (10 * day), t0 + (40 * day));
  CHECK(zoomed.clamped_into(later, 6min).window() ==
        range(t0 + (10 * day), t0 + (25 * day)));

  // A span narrower than the window becomes the window.
  const core::TimeRange short_span = range(t0, t0 + (10 * day));
  CHECK(zoomed.clamped_into(short_span, 6min).at_full_span());

  // The new content's step sets the new minimum.
  const view::Viewport close = full.zoomed(t0 + (10 * day), 1e-300);
  CHECK(width(close) == 1h);
  const view::Viewport coarse = close.clamped_into(full.span(), 1h);
  CHECK(coarse.minimum_width() == 10h);
  CHECK(width(coarse) == 10h);
  check_invariants(coarse);
}

TEST_CASE("times and fractions of the window", "[view][viewport]") {
  const view::Viewport v = month().zoomed(t0 + (10 * day), 0.5);  // 5d-20d
  CHECK(v.time_at(0.0) == t0 + (5 * day));
  CHECK(v.time_at(1.0) == t0 + (20 * day));
  CHECK(v.time_at(0.2) == t0 + (8 * day));
  CHECK(v.time_at(-5.0) == t0 + (5 * day));
  CHECK(v.time_at(5.0) == t0 + (20 * day));
  CHECK(v.time_at(not_a_number) == t0 + (5 * day));
  CHECK(v.time_at(infinity) == t0 + (20 * day));

  CHECK(v.fraction_of(t0 + (5 * day)) == 0.0);
  CHECK(v.fraction_of(t0 + (20 * day)) == 1.0);
  CHECK(v.fraction_of(t0 + (8 * day)) == 0.2);
  CHECK(v.fraction_of(t0) < 0.0);
  CHECK(v.fraction_of(core::Time{Duration::max()}) > 1.0);
  CHECK(std::isfinite(v.fraction_of(core::Time{Duration::min()})));
}

TEST_CASE("every operation keeps the invariants", "[view][viewport]") {
  // A fixed seed: a failure must reproduce.
  std::seed_seq seed{2026, 12, 21};
  std::mt19937_64 random{seed};
  std::uniform_int_distribution<Duration::rep> begin_ms{-core::max_abs_time_ms,
                                                        core::max_abs_time_ms};
  std::uniform_int_distribution<int> magnitude{0, 54};
  std::uniform_int_distribution<int> op{0, 5};
  std::uniform_real_distribution<double> unit{-0.5, 1.5};
  std::uniform_int_distribution<int> factor_exponent{-320, 300};
  const auto any_duration = [&] {
    const auto bits = magnitude(random);
    const Duration::rep top = (Duration::rep{1} << bits);
    return Duration{
        std::uniform_int_distribution<Duration::rep>{-top, top}(random)};
  };
  for (int run = 0; run < 200; ++run) {
    const core::Time begin{Duration{begin_ms(random)}};
    const Duration length = std::chrono::abs(any_duration()) + 1ms;
    const core::Time end = begin + length;  // may pass the limit: clamped
    std::optional<Duration> smallest = any_duration();
    view::Viewport v = view::Viewport::make(range(begin, end), smallest);
    check_invariants(v);
    check_laws(v, smallest, random);
    for (int step = 0; step < 50; ++step) {
      switch (op(random)) {
        case 0:
          v = v.zoomed(v.time_at(unit(random)),
                       std::pow(10.0, factor_exponent(random) / 50.0));
          break;
        case 1:
          v = v.panned(any_duration());
          break;
        case 2:
          v = v.panned_by_fraction(unit(random));
          break;
        case 3:
          v = v.zoomed(v.time_at(unit(random)), std::pow(10.0, 300.0));
          break;
        case 4:
          smallest = any_duration();
          v = v.clamped_into(
              range(v.span().begin() - std::chrono::abs(any_duration()),
                    v.span().end()),
              smallest);
          break;
        default:
          v = v.reset();
          break;
      }
      check_invariants(v);
      check_laws(v, smallest, random);
    }
  }
}

TEST_CASE("the viewport laws hold on a month of data", "[view][viewport]") {
  std::seed_seq seed{2026, 12, 22};
  std::mt19937_64 random{seed};
  const view::Viewport v = month();
  const core::Time anchor = t0 + (10 * day);
  for (const view::Viewport& w :
       {v, v.zoomed(anchor, 0.5), v.zoomed(anchor, 0.01).panned(-3 * day),
        v.zoomed(anchor, 1e-300),
        v.zoomed(anchor, 0.2).panned(Duration::max())}) {
    for (int i = 0; i < 20; ++i) {
      check_laws(w, 6min, random);
    }
  }
}

TEST_CASE("a window starts where it is told, as wide as it was",
          "[view][viewport]") {
  const view::Viewport v = month().zoomed(t0, 0.5);
  CHECK(v.starting_at(t0 + (3 * day)).window() ==
        range(t0 + (3 * day), t0 + (18 * day)));
  CHECK(v.starting_at(t0 - day) == v);
  CHECK(v.starting_at(core::Time::max()).window() ==
        range(t0 + (15 * day), t0 + (30 * day)));
  CHECK(v.starting_at(core::Time::min()) == v);
  CHECK(month().starting_at(t0 + day) == month());
}

TEST_CASE("one end of a window moves and the other stays", "[view][viewport]") {
  const view::Viewport v =
      month().zoomed(t0, 1.0 / 3.0).starting_at(t0 + (10 * day));
  REQUIRE(v.window() == range(t0 + (10 * day), t0 + (20 * day)));
  CHECK(v.with_start(t0 + (4 * day)).window() ==
        range(t0 + (4 * day), t0 + (20 * day)));
  CHECK(v.with_end(t0 + (11 * day)).window() ==
        range(t0 + (10 * day), t0 + (11 * day)));

  // The span's ends stop them.
  CHECK(v.with_start(core::Time::min()).window() == range(t0, t0 + (20 * day)));
  CHECK(v.with_end(core::Time::max()).window() ==
        range(t0 + (10 * day), t0 + (30 * day)));
  CHECK(v.with_start(t0).with_end(t0 + (30 * day)).at_full_span());

  // Never past the other end: the minimum, an hour, stays.
  CHECK(v.with_start(core::Time::max()).window() ==
        range(t0 + (20 * day) - 1h, t0 + (20 * day)));
  CHECK(v.with_end(core::Time::min()).window() ==
        range(t0 + (10 * day), t0 + (10 * day) + 1h));
}
