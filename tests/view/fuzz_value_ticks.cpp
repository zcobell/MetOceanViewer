// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: autoscale and value_ticks (docs/chart-design.md
// section 5.6). The input is four doubles (a visible range [a, b], an
// extent and a spacing), optionally followed by an aiming block: a flag
// byte (odd: aim), a 16-bit interval count (mod 1001) and a 16-bit ulp
// count. Aimed, b is a plus that many ulps (near-flat ranges) and the
// spacing gives exactly that many intervals, so mid-range counts are as
// common as 0 and 1000.
//
// autoscale must accept exactly the finite, ordered ranges and make a
// PlotRange that holds them, keeps its invariant and maps min to 0 and max
// to 1; with_headroom must keep all that and lower neither end. value_ticks
// must give a finite positive step of the form {1, 2,
// 2.5, 5} x 10^k; at most max(intervals + 1, 3) ticks, strictly
// increasing, inside the range and in [0, 1] on it, with every multiple of
// the step in it; adjacent ticks at least min_spacing apart on screen,
// but for the widest step there is; and labels that are all distinct. Under
// the fuzz preset's UBSan this also covers every double-to-integer
// conversion.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <ranges>
#include <string>
#include <variant>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/tick_space.hpp"
#include "mov/view/value_axis.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

namespace view = mov::view;

constexpr std::size_t raw_size = 4 * sizeof(double);
constexpr std::size_t aimed_size = raw_size + 1 + 2 + 2;
constexpr double largest = std::numeric_limits<double>::max();

void require(bool condition) {
  if (not condition) {
    std::abort();
  }
}

double ulp_of(double x) {
  return x < largest ? std::nextafter(x, largest) - x
                     : x - std::nextafter(x, 0.0);
}

std::uint16_t u16_at(const std::uint8_t* p) {
  return static_cast<std::uint16_t>(p[0] | (static_cast<unsigned>(p[1]) << 8U));
}

void check_range(const view::PlotRange& r) {
  const double size = std::max(std::abs(r.min()), std::abs(r.max()));
  require(std::isfinite(r.min()) and std::isfinite(r.max()));
  require(r.min() < r.max());
  require(r.max() - r.min() > 64.0 * ulp_of(size));
  require(r.fraction_of(r.min()) == 0.0);
  require(r.fraction_of(r.max()) == 1.0);
}

// m x 10^k for m in {1, 2, 2.5, 5}, to within the rounding of a computed
// power (checked where powers of ten are normal doubles).
bool is_ladder_step(double step) {
  if (step < 1e-290) {
    return true;
  }
  const double k = std::floor(std::log10(step));
  const double m = step / std::pow(10.0, k);
  return std::ranges::any_of(
      std::array{1.0, 2.0, 2.5, 5.0, 10.0},
      [m](double c) { return std::abs(m - c) <= 1e-9 * c; });
}

int digits_of(const view::LabelNotation& n) {
  if (const auto* f = std::get_if<view::FixedNotation>(&n)) {
    return f->decimals;
  }
  return std::get<view::ScientificNotation>(n).significant;
}

void check_notation(const view::ValueTicks& ticks) {
  const view::LabelNotation n = ticks.notation();
  if (const auto* f = std::get_if<view::FixedNotation>(&n)) {
    require(f->decimals >= 0 and f->decimals <= view::max_tick_decimals);
  } else {
    const auto& s = std::get<view::ScientificNotation>(n);
    require(s.significant >= 1 and
            s.significant <= view::max_significant_digits);
  }
  const view::LabelNotation readout = view::value_notation(ticks);
  require(readout.index() == n.index());
  require(digits_of(readout) >= digits_of(n));
}

// Whether adjacent ticks are at least min_spacing_px apart on screen,
// compared as fractions of the axis: those stay normal doubles where a
// subnormal extent would round pixel positions to whole units. A tick is
// its multiple of the step rounded to a double, so a gap may fall short by
// two ulps of the range's magnitude (8 % of a 12-ulp step near -1e308; a
// few 1e-16 of a gap at ordinary magnitudes), plus fraction_of's own
// rounding.
bool gaps_leave_room(const view::PlotRange& r, view::TickSpace space,
                     const std::vector<double>& values) {
  const double room = space.min_spacing_px / space.extent_px;
  const double size = std::max(std::abs(r.min()), std::abs(r.max()));
  const double half_width = (r.max() / 2.0) - (r.min() / 2.0);
  const double slack = (ulp_of(size) / half_width) +
                       (8.0 * std::numeric_limits<double>::epsilon());
  const auto at = values | std::views::transform(
                               [&r](double v) { return r.fraction_of(v); });
  return std::ranges::adjacent_find(at, [room, slack](double a, double b) {
           return b - a < room - slack;
         }) == at.end();
}

void check_ticks(const view::PlotRange& r, view::TickSpace space) {
  const view::ValueTicks ticks = view::value_ticks(r, space);
  const double step = ticks.step();
  require(std::isfinite(step) and step > 0.0);
  require(is_ladder_step(step));
  check_notation(ticks);
  const std::size_t intervals = view::tick_intervals(space);
  require(intervals <= view::max_tick_intervals);
  require(ticks.count() <= std::max<std::size_t>(intervals + 1, 3));
  require(static_cast<double>(std::abs(ticks.first())) +
              static_cast<double>(ticks.count()) <=
          0x1.0p51);

  const std::vector<double> values = mov::core::to_vector(ticks.values());
  require(std::ranges::adjacent_find(values, std::ranges::greater_equal{}) ==
          values.end());
  require(std::ranges::all_of(values, [&r](double v) {
    const double f = r.fraction_of(v);
    return r.contains(v) and f >= 0.0 and f <= 1.0;
  }));
  const double before = static_cast<double>(ticks.first() - 1) * step;
  const double after =
      static_cast<double>(ticks.first() +
                          static_cast<std::int64_t>(ticks.count())) *
      step;
  require(before < r.min() and after > r.max());

  // The labels have their room on screen, but for the widest step there is,
  // 1e308, where a wider one was wanted.
  if (intervals >= 1 and step < 0.9e308) {
    require(gaps_leave_room(r, space, values));
  }

  std::vector<std::string> labels =
      mov::core::to_vector(values | std::views::transform([&ticks](double v) {
                             return view::reference_label(v, ticks.notation());
                           }));
  std::ranges::sort(labels);
  require(std::ranges::adjacent_find(labels) == labels.end());
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size < raw_size) {
    return 0;
  }
  double a = 0.0;
  double b = 0.0;
  view::TickSpace space{.extent_px = 0.0, .min_spacing_px = 0.0};
  std::memcpy(&a, data, sizeof a);
  std::memcpy(&b, data + sizeof a, sizeof b);
  std::memcpy(&space.extent_px, data + (2 * sizeof a), sizeof(double));
  std::memcpy(&space.min_spacing_px, data + (3 * sizeof a), sizeof(double));
  if (size >= aimed_size and (data[raw_size] & 1U) != 0 and std::isfinite(a)) {
    const double intervals = u16_at(data + raw_size + 1) % 1001U;
    const double ulps = u16_at(data + raw_size + 3);
    b = a + (ulps * ulp_of(std::abs(a)));
    if (not std::isfinite(b)) {
      b = a;
    }
    if (not std::isfinite(space.extent_px) or space.extent_px <= 0.0) {
      space.extent_px = 400.0;
    }
    space.min_spacing_px = space.extent_px / (intervals + 0.5);
  }

  const auto range = view::autoscale(mov::core::ValueRange{.min = a, .max = b});
  const bool acceptable = std::isfinite(a) and std::isfinite(b) and a <= b;
  require(range.has_value() == acceptable);
  check_ticks(view::PlotRange::initial(), space);
  if (not range) {
    return 0;
  }
  check_range(*range);
  require(range->contains(a) and range->contains(b));
  check_ticks(*range, space);
  // A plot's, which ends on whole steps.
  const auto whole = view::on_whole_steps(
      mov::core::ValueRange{.min = a, .max = b}, tick_intervals(space));
  if (not whole) {
    std::abort();
  }
  check_range(whole->range);
  require(whole->range.contains(a) and whole->range.contains(b));
  check_ticks(whole->range, space);
  require(std::ranges::all_of(whole->ticks.values(), [&whole](double tick) {
    return whole->range.contains(tick);
  }));
  // It ends on ticks, but where it is autoscale's: only for heights too close
  // for two multiples, or next to the largest double.
  const double magnitude = std::max(std::abs(a), std::abs(b));
  const bool ordinary = b - a > 256.0 * ulp_of(magnitude) and magnitude < 1e307;
  if (ordinary or whole->range != *range) {
    require(whole->ticks.values().front() == whole->range.min());
    require(whole->ticks.values().back() == whole->range.max());
  }
  // The first pane's headroom (K23), over a share as arbitrary as the space.
  const view::PlotRange raised =
      view::with_headroom(*range, space.min_spacing_px / space.extent_px);
  check_range(raised);
  require(raised.min() == range->min() and raised.max() >= range->max());
  check_ticks(raised, space);
  return 0;
}
