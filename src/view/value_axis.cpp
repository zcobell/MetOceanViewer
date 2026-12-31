// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/value_axis.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>

#include "mov/core/finite.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/view/tick_space.hpp"
#include "saturated.hpp"

namespace mov::view {

namespace {

constexpr double largest = std::numeric_limits<double>::max();
constexpr double lowest = std::numeric_limits<double>::lowest();
constexpr double denorm_min = std::numeric_limits<double>::denorm_min();

// A PlotRange is wider than this many ulps of its magnitude. Labels do not
// depend on it: value_ticks' notation keeps them apart at any width.
constexpr double range_ulps = 64.0;
// A tick step is at least this many ulps of the range's magnitude: then
// two consecutive multiples of it differ by more than the rounding of
// either, and the multiples' indices stay within max_tick_index.
constexpr double step_ulps = 4.0;
// |lo / step| and |hi / step| are at most this for a step of at least
// step_ulps ulps of the magnitude: magnitude / ulp(magnitude) < 2^53.
// Used only by an assert, so unused where NDEBUG is defined.
[[maybe_unused]] constexpr double max_tick_index = 0x1.0p51;
// The padding on each side, as a share of the width.
constexpr double padding_share = 0.05;

// The decimal exponents a double's powers of ten span: 1e-323 is the
// smallest nonzero one (a subnormal), 1e308 the largest finite one.
constexpr int lowest_exponent = -323;
constexpr int highest_exponent = 308;

// 10^k for k in [0, 22]: exact doubles, as written.
constexpr std::array<double, 23> exact_powers{
    1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
    1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
constexpr int exact_exponent = 22;

// 10^k for k in [lowest_exponent, highest_exponent], by multiplying or
// dividing exact powers: no log10, no pow. A normal result is within a few
// ulps of the true power (at most 15 roundings). A subnormal one is not:
// the relative error grows as the result shrinks (power_of_ten(-323) is 2
// x denorm_min, 1.2 % below 1e-323). Callers only compare with it and take
// it as a candidate step, neither of which needs the exact power. A
// negative exponent divides step by step, so 1e-323 does not pass through
// 1e323, which overflows.
constexpr double power_of_ten(int k) noexcept {
  const bool negative = k < 0;
  const int magnitude = negative ? -k : k;
  const double chunk = exact_powers[exact_exponent];
  double power = 1.0;
  for (int i = 0; i < magnitude / exact_exponent; ++i) {
    power = negative ? power / chunk : power * chunk;
  }
  const double rest =
      exact_powers[static_cast<std::size_t>(magnitude % exact_exponent)];
  return negative ? power / rest : power * rest;
}

// The decimal exponent of a finite x > 0: the largest k in
// [lowest_exponent, highest_exponent] with power_of_ten(k) <= x
// (lowest_exponent for an x below 1e-323). frexp gives an estimate within
// one of it; the loops correct that and are bounded by the exponent range.
int decimal_exponent(double x) noexcept {
  int binary = 0;
  static_cast<void>(std::frexp(x, &binary));  // x in [2^(binary-1), 2^binary)
  constexpr double log10_of_2 = 0.30102999566398120;
  int k = static_cast<int>(std::floor((binary - 1) * log10_of_2));
  k = std::clamp(k, lowest_exponent, highest_exponent);
  while (k < highest_exponent and power_of_ten(k + 1) <= x) {
    ++k;
  }
  while (k > lowest_exponent and power_of_ten(k) > x) {
    --k;
  }
  return k;
}

// The distance from a finite x >= 0 to the next double up (down, at the
// largest double, which has no next).
double ulp(double x) noexcept {
  return x < largest ? std::nextafter(x, largest) - x
                     : x - std::nextafter(x, 0.0);
}

// v, with an overflow to an infinity brought back to the nearest finite
// double.
double finite_or_limit(double v) noexcept {
  return std::clamp(v, lowest, largest);
}

// The PlotRange invariant, over finite lo and hi.
bool wide_enough(double lo, double hi) noexcept {
  const double magnitude_of_range = std::max(std::abs(lo), std::abs(hi));
  // hi - lo is +inf from the lowest to the largest double: wide enough.
  return lo < hi and hi - lo > range_ulps * ulp(magnitude_of_range);
}

}  // namespace

double fraction_between(double value, double low, double high) noexcept {
  const double width = high - low;
  const double from_low = value - low;
  if (core::is_finite(width) and core::is_finite(from_low)) {
    return from_low / width;
  }
  // A difference past the largest double (the range from the lowest double
  // to the largest, or a value far beyond the range): halve first. Values
  // that large halve exactly, and each half-difference is finite.
  return ((value / 2.0) - (low / 2.0)) / ((high / 2.0) - (low / 2.0));
}

double PlotRange::fraction_of(double value) const noexcept {
  return fraction_between(value, min_, max_);
}

std::optional<PlotRange> PlotRange::holding(core::ValueRange visible) noexcept {
  const double a = visible.min;
  const double b = visible.max;
  if (not core::is_finite(a) or not core::is_finite(b) or b < a) {
    return std::nullopt;
  }
  // 5 % of the width, as a difference of shares, so it cannot overflow.
  const double padding = (padding_share * b) - (padding_share * a);
  const double lo = finite_or_limit(a - padding);
  const double hi = finite_or_limit(b + padding);
  if (wide_enough(lo, hi)) {
    return PlotRange{lo, hi};
  }
  // Flat or near-flat: plus or minus a power of ten at the center's order
  // of magnitude (one at zero), at least 128 subnormal steps. That is more
  // than a tenth of |center|, so the range holds [a, b] and is wide enough.
  // std::midpoint keeps a subnormal center (a / 2 + b / 2 rounds
  // denorm_min to 0).
  const double centre = std::midpoint(a, b);
  const double size = std::abs(centre);
  const double order = size == 0.0 ? 1.0 : power_of_ten(decimal_exponent(size));
  const double half_width = std::max(order, 2.0 * range_ulps * denorm_min);
  return PlotRange{finite_or_limit(centre - half_width),
                   finite_or_limit(centre + half_width)};
}

std::optional<PlotRange> autoscale(
    std::optional<core::ValueRange> visible) noexcept {
  return visible.and_then(&PlotRange::holding);
}

PlotRange with_headroom(PlotRange range, double fraction) noexcept {
  constexpr double most = 0.5;
  if (not core::is_finite(fraction) or not(fraction > 0.0)) {
    return range;
  }
  const double share = std::min(fraction, most);
  // max + (max - min) share / (1 - share), the addition split in two halves
  // of the width, which may exceed the largest double.
  const double half_width = (range.max_ / 2.0) - (range.min_ / 2.0);
  const double half_raise = finite_or_limit(half_width * share / (1.0 - share));
  const double raised =
      finite_or_limit(finite_or_limit(range.max_ + half_raise) + half_raise);
  // A near-flat range raised across a power of two could be too narrow for
  // the coarser doubles there: it stays as it is.
  return wide_enough(range.min_, raised) ? PlotRange{range.min_, raised}
                                         : range;
}

namespace {

// The mantissas of a tick step, smallest first, with the decimals each
// adds to its power of ten's: 2.5 x 10^k needs one more than 10^k.
struct Mantissa {
  double value;
  int extra_decimals;
};
constexpr std::array<Mantissa, 4> mantissas{
    {{.value = 1.0, .extra_decimals = 0},
     {.value = 2.0, .extra_decimals = 0},
     {.value = 2.5, .extra_decimals = 1},
     {.value = 5.0, .extra_decimals = 0}}};

// A candidate step: its value, the exponent of its power of ten and its
// mantissa's extra decimals.
struct Step {
  double value;
  int exponent;
  int extra_decimals;
};

// 1, 2, 2.5 and 5 x 10^k for k from `from` up, increasing, ending at
// 1 x 10^`to` (from <= to). Each candidate is computed from its index,
// never by multiplying the previous one.
auto ladder(int from, int to) noexcept {
  const int count = (4 * (to - from)) + 1;
  return std::views::iota(0, count) |
         std::views::transform([from](int i) noexcept {
           const int k = from + (i / 4);
           const Mantissa& m = mantissas[static_cast<std::size_t>(i % 4)];
           return Step{.value = m.value * power_of_ten(k),
                       .exponent = k,
                       .extra_decimals = m.extra_decimals};
         });
}

// How much of the axis a step takes, as a share of the range's width. Where
// that width passes the largest double, both are halved.
double share_of(PlotRange range, double step) noexcept {
  const double width = range.max() - range.min();
  return core::is_finite(width)
             ? step / width
             : (step / 2.0) / ((range.max() / 2.0) - (range.min() / 2.0));
}

// The multiples of a step inside a range: [first, last], empty when
// last < first.
struct Multiples {
  std::int64_t first;
  std::int64_t last;

  [[nodiscard]] std::size_t count() const noexcept {
    return last < first ? 0 : static_cast<std::size_t>(last - first) + 1;
  }
};

// What an index is worth: i x step, rounded.
auto multiples_of(double step) noexcept {
  return
      [step](std::int64_t i) noexcept { return static_cast<double>(i) * step; };
}
auto indices_around(double integral) noexcept {
  const std::int64_t e = detail::saturated_int64(integral);
  return std::views::iota(e - 1, e + 2);
}

// The first i whose multiple i x step, rounded, is at or above `value`, or
// above it, by a binary search over the three indices around `near`, which is
// within one of it.
std::int64_t first_at_or_above(double value, double step,
                               double near) noexcept {
  const auto window = indices_around(near);
  return window.front() +
         static_cast<std::int64_t>(std::ranges::distance(
             window.begin(),
             std::ranges::lower_bound(window, value, std::ranges::less{},
                                      multiples_of(step))));
}
std::int64_t first_above(double value, double step, double near) noexcept {
  const auto window = indices_around(near);
  return window.front() +
         static_cast<std::int64_t>(std::ranges::distance(
             window.begin(),
             std::ranges::upper_bound(window, value, std::ranges::less{},
                                      multiples_of(step))));
}

// The multiples of `step` inside [lo, hi], as computed (i x step, rounded).
// Precondition: |lo / step| and |hi / step| are at most max_tick_index.
// Then each quotient errs by less than 1/4 (an ulp below 2^51 is at most
// 1/2) and each product by less than step / 8 (half an ulp of the
// magnitude, and step >= 4 ulps), so the first multiple at or above lo is
// within one of ceil(lo / step), and the last at or below hi within one of
// floor(hi / step): a three-index window around each holds it. The
// products increase with the index (rounding is monotone), so each end is
// a binary search over its window. (fuzz_value_ticks found -105 x 1e306
// rounding onto a range's min while -1.05e308 / 1e306 rounds to
// -104.99999999999999.)
Multiples multiples_inside(double lo, double hi, double step) noexcept {
  assert(std::abs(lo / step) <= max_tick_index and
         std::abs(hi / step) <= max_tick_index);
  return {.first = first_at_or_above(lo, step, std::ceil(lo / step)),
          .last = first_above(hi, step, std::floor(hi / step)) - 1};
}

// The other way out: from the last multiple at or below lo to the first at or
// above hi, as computed too. The rounded quotients alone would miss: 1.4 / 0.02
// is 70, and 70 x 0.02 is above 1.4. Precondition as above.
Multiples multiples_around(double lo, double hi, double step) noexcept {
  assert(std::abs(lo / step) <= max_tick_index and
         std::abs(hi / step) <= max_tick_index);
  return {.first = first_above(lo, step, std::floor(lo / step)) - 1,
          .last = first_at_or_above(hi, step, std::ceil(hi / step))};
}

// The share of the axis that two ticks must be apart, in (0, 1]; nullopt
// without room for a label. At least 1 / max_tick_intervals, which bounds the
// ticks.
std::optional<double> least_share(TickSpace space) noexcept {
  if (tick_intervals(space) == 0) {
    return std::nullopt;
  }
  return std::max(space.min_spacing_px / space.extent_px,
                  1.0 / static_cast<double>(max_tick_intervals));
}

// The step of value_ticks' spacing rule (see its comment): the first
// candidate of at least step_ulps ulps that meets the rule or is wider
// than the range's magnitude (past it only 0 is a multiple), from the power
// of ten just below the smallest step the rule can allow. When no candidate
// fits (a magnitude past 1e308), the widest, 1e308.
Step choose_step(PlotRange range, TickSpace space) noexcept {
  const double lo = range.min();
  const double hi = range.max();
  const double size = std::max(std::abs(lo), std::abs(hi));
  const double least = step_ulps * ulp(size);
  const std::optional<double> share = least_share(space);
  const std::size_t most = tick_intervals(space) + 1;
  const auto fits = [&](const Step& s) noexcept {
    if (s.value < least) {
      return false;
    }
    // The count: a step that is just as wide as the rounded share may have
    // one multiple more than there is room for.
    return s.value > size or
           (share and share_of(range, s.value) >= *share and
            multiples_inside(lo, hi, s.value).count() <= most);
  };
  // Halved, as the width may exceed the largest double.
  const double half_width = (hi / 2.0) - (lo / 2.0);
  const double target = std::max(
      share ? finite_or_limit(half_width * *share * 2.0) : size, least);
  const auto steps =
      ladder(std::max(decimal_exponent(target) - 1, lowest_exponent),
             highest_exponent);
  const auto it = std::ranges::find_if(steps, fits);
  return it != steps.end() ? *it : steps.back();
}

// The widest candidate of at least step_ulps ulps with a multiple in
// [lo, hi], for a pane with room for one label whose rule step has none.
// Such a range does not hold 0, so no candidate wider than its magnitude
// has a multiple in it: the search runs down from the first power of ten
// past the magnitude. Mathematically the widest such candidate has one
// multiple inside: of two consecutive multiples of 1, 2.5 or 5 x 10^k one
// is a multiple of the next candidate, and two multiples of 2 x 10^k
// apart hold one of 2.5 x 10^k. nullopt never happens for a PlotRange (a
// candidate below 10 ulps has a multiple in a range wider than 64), but
// it is total.
std::optional<Step> one_tick_step(double lo, double hi) noexcept {
  const double size = std::max(std::abs(lo), std::abs(hi));
  const double least = step_ulps * ulp(size);
  const auto steps =
      ladder(decimal_exponent(least),
             std::min(decimal_exponent(size) + 1, highest_exponent)) |
      std::views::reverse;
  const auto it = std::ranges::find_if(steps, [&](const Step& s) noexcept {
    return s.value >= least and multiples_inside(lo, hi, s.value).count() > 0;
  });
  return it != steps.end() ? std::optional{*it} : std::nullopt;
}

// The most ticks value_ticks returns for `intervals` (its comment).
std::size_t tick_bound(std::size_t intervals) noexcept {
  return std::max<std::size_t>(intervals + 1, 3);
}

// How std::format writes a notation: the floating-point format and the
// precision ("{:.Nf}" or "{:.Ne}").
struct Spec {
  std::chars_format format;
  int precision;
};

Spec spec_of(const LabelNotation& notation) noexcept {
  if (const auto* f = std::get_if<FixedNotation>(&notation)) {
    return {.format = std::chars_format::fixed,
            .precision = std::max(f->decimals, 0)};
  }
  const auto* s = std::get_if<ScientificNotation>(&notation);
  return {.format = std::chars_format::scientific,
          .precision = s == nullptr ? 0 : std::max(s->significant - 1, 0)};
}

// A tick label written into a buffer with std::to_chars, so that
// value_ticks compares labels without allocating or throwing. std::format
// writes a double as to_chars does with the same format and precision, so
// these are reference_label's characters. A label that does not fit (no
// tick label is longer than 28 characters fixed, 24 scientific) equals
// any other label, which can only add a digit.
struct Label {
  std::array<char, 48> text{};
  std::size_t size = 0;
  bool fits = false;

  friend bool operator==(const Label& a, const Label& b) noexcept {
    return not a.fits or not b.fits or
           std::string_view{a.text.data(), a.size} ==
               std::string_view{b.text.data(), b.size};
  }
};

Label label_of(double value, LabelNotation notation) noexcept {
  Label out;
  const Spec spec = spec_of(notation);
  char* const begin = out.text.data();
  const auto [end, error] = std::to_chars(begin, begin + out.text.size(), value,
                                          spec.format, spec.precision);
  out.fits = error == std::errc{};
  out.size = out.fits ? static_cast<std::size_t>(end - begin) : 0;
  return out;
}

// Scientific labels for ticks of `step` whose largest |tick| is `widest`:
// the digits from that tick's exponent down to the step's last one. The
// exponent is taken at widest + step / 2, so a label that rounds up to the
// next power of ten still has the digits.
ScientificNotation scientific_for(const Step& step, double widest) noexcept {
  const int exponent =
      widest > 0.0
          ? decimal_exponent(finite_or_limit(widest + (step.value / 2.0)))
          : step.exponent;
  return ScientificNotation{
      .exponent = exponent,
      .significant =
          std::clamp(exponent - step.exponent + step.extra_decimals + 1, 1,
                     max_significant_digits)};
}

// The labels' notation: the step's own (fixed with its decimals, or
// scientific below 1e-10 or from scientific_magnitude up); then one digit
// more; then 17 significant digits; the first under which no two adjacent
// ticks read the same. With one digit more the label resolution is a
// tenth of the step's while adjacent ticks are at least three quarters of
// a step apart (the step less an ulp of the magnitude), so the labels
// differ unless power_of_ten's rounding misjudged an exponent; 17 digits,
// which tell any two doubles apart, are the guard for that.
LabelNotation notation_for(const Step& step, std::int64_t first,
                           std::size_t count) noexcept {
  const auto multiple = [&step](std::int64_t m) noexcept {
    return static_cast<double>(m) * step.value;
  };
  const auto values =
      std::views::iota(first, first + static_cast<std::int64_t>(count)) |
      std::views::transform(multiple);
  const double widest =
      count == 0 ? 0.0
                 : std::max(std::abs(values.front()), std::abs(values.back()));
  const int decimals = std::max(step.extra_decimals - step.exponent, 0);
  const ScientificNotation scientific = scientific_for(step, widest);
  const LabelNotation natural =
      widest < scientific_magnitude and decimals <= max_tick_decimals
          ? LabelNotation{FixedNotation{.decimals = decimals}}
          : LabelNotation{scientific};
  const LabelNotation finer =
      std::holds_alternative<FixedNotation>(natural)
          ? (decimals < max_tick_decimals
                 ? LabelNotation{FixedNotation{.decimals = decimals + 1}}
                 : LabelNotation{scientific})
          : LabelNotation{ScientificNotation{
                .exponent = scientific.exponent,
                .significant = std::min(scientific.significant + 1,
                                        max_significant_digits)}};
  const LabelNotation exact{ScientificNotation{
      .exponent = scientific.exponent, .significant = max_significant_digits}};
  const auto distinct = [&values](const LabelNotation& n) noexcept {
    return std::ranges::adjacent_find(values,
                                      [&n](double a, double b) noexcept {
                                        return label_of(a, n) == label_of(b, n);
                                      }) == values.end();
  };
  const std::array<LabelNotation, 3> candidates{natural, finer, exact};
  const auto it = std::ranges::find_if(candidates, distinct);
  return it != candidates.end() ? *it : exact;
}

}  // namespace

std::string reference_label(double value, LabelNotation notation) {
  const Spec spec = spec_of(notation);
  return spec.format == std::chars_format::fixed
             ? std::format("{:.{}f}", value, spec.precision)
             : std::format("{:.{}e}", value, spec.precision);
}

ValueTicks value_ticks(PlotRange range, TickSpace space) noexcept {
  const double lo = range.min();
  const double hi = range.max();
  const std::size_t intervals = tick_intervals(space);
  const Step rule = choose_step(range, space);
  const Multiples at_rule = multiples_inside(lo, hi, rule.value);
  const std::optional<Step> one = at_rule.count() == 0 and intervals >= 1
                                      ? one_tick_step(lo, hi)
                                      : std::nullopt;
  const Step step = one.value_or(rule);
  const Multiples m = one ? multiples_inside(lo, hi, step.value) : at_rule;
  // The bound holds by the step's choice; the clamp keeps it if a broken
  // precondition (which the assert above reports) ever saturates an index.
  const std::size_t count = std::min(m.count(), tick_bound(intervals));
  return ValueTicks{
      ValueTicks::Fields{.step = step.value,
                         .first = m.first,
                         .count = count,
                         .notation = notation_for(step, m.first, count)}};
}

std::optional<WholeSteps> on_whole_steps(
    std::optional<core::ValueRange> visible, std::size_t intervals) noexcept {
  const std::optional<PlotRange> padded = autoscale(visible);
  if (not visible or not padded) {
    return std::nullopt;
  }
  const TickSpace space{.extent_px = static_cast<double>(intervals),
                        .min_spacing_px = 1.0};
  const Step step = choose_step(*padded, space);
  const Multiples m = multiples_around(visible->min, visible->max, step.value);
  const double lo = static_cast<double>(m.first) * step.value;
  const double hi = static_cast<double>(m.last) * step.value;
  if (not core::is_finite(lo) or not core::is_finite(hi) or
      not wide_enough(lo, hi)) {
    return WholeSteps{.range = *padded, .ticks = value_ticks(*padded, space)};
  }
  return WholeSteps{.range = PlotRange{lo, hi},
                    .ticks = ValueTicks{ValueTicks::Fields{
                        .step = step.value,
                        .first = m.first,
                        .count = m.count(),
                        .notation = notation_for(step, m.first, m.count())}}};
}

}  // namespace mov::view
