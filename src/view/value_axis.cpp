// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/value_axis.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

#include "mov/core/finite.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/view/tick_space.hpp"

namespace mov::view {

namespace {

constexpr double largest = std::numeric_limits<double>::max();
constexpr double lowest = std::numeric_limits<double>::lowest();
constexpr double denorm_min = std::numeric_limits<double>::denorm_min();

// A PlotRange is wider than this many ulps of its magnitude.
constexpr double range_ulps = 64.0;
// A tick step is at least this many ulps of the range's magnitude: then
// two consecutive multiples of it differ by more than the rounding of
// either, and the multiples' indices stay below 2^51.
constexpr double step_ulps = 4.0;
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
// dividing exact powers (at most 15 roundings: within a few ulps of the
// true power, which no caller needs exactly). No log10, no pow.
// A negative exponent divides step by step, so 1e-323 does not pass
// through 1e323, which overflows.
double power_of_ten(int k) noexcept {
  const bool negative = k < 0;
  int left = negative ? -k : k;
  double power = 1.0;
  const auto apply = [negative, &power](double factor) noexcept {
    power = negative ? power / factor : power * factor;
  };
  while (left > exact_exponent) {
    apply(exact_powers[exact_exponent]);
    left -= exact_exponent;
  }
  apply(exact_powers[static_cast<std::size_t>(left)]);
  return power;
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

double PlotRange::fraction_of(double value) const noexcept {
  const double width = max_ - min_;
  if (core::is_finite(width)) {
    return (value - min_) / width;
  }
  // From the lowest to the largest double: halve first, which is exact
  // for values this large and keeps both differences finite.
  return ((value / 2.0) - (min_ / 2.0)) / ((max_ / 2.0) - (min_ / 2.0));
}

std::optional<PlotRange> autoscale(
    std::optional<core::ValueRange> visible) noexcept {
  if (not visible) {
    return std::nullopt;
  }
  const double a = visible->min;
  const double b = visible->max;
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
  // Flat or near-flat: plus or minus a power of ten at the centre's order
  // of magnitude (one at zero), at least 128 subnormal steps. That is more
  // than a tenth of |centre|, so the range holds [a, b] and is wide enough.
  const double centre = (a / 2.0) + (b / 2.0);
  const double size = std::abs(centre);
  const double order = size == 0.0 ? 1.0 : power_of_ten(decimal_exponent(size));
  const double half_width = std::max(order, 2.0 * range_ulps * denorm_min);
  return PlotRange{finite_or_limit(centre - half_width),
                   finite_or_limit(centre + half_width)};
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

struct Step {
  double value;
  int decimals;
};

// The multiples of `step` inside [lo, hi], as computed (i * step, rounded):
// [ceil(lo / step), floor(hi / step)], corrected by one at either end where
// the quotient and the product round differently (fuzz_value_ticks found
// -105 * 1e306 rounding onto a range's min while -1.05e308 / 1e306 rounds
// to -104.99999999999999). Precondition: step >= step_ulps ulps of the
// magnitude, so both indices are below 2^51 and convert exactly.
struct Multiples {
  std::int64_t first;
  std::int64_t last;
};
// An integral double as an index, saturated at +-2^60 (NaN at +2^60), so
// the conversion is defined for every input. The precondition above keeps
// real inputs far inside.
std::int64_t saturated_index(double integral) noexcept {
  constexpr double limit = 0x1.0p60;
  if (not(std::abs(integral) < limit)) {
    return integral < 0.0 ? -(std::int64_t{1} << 60) : std::int64_t{1} << 60;
  }
  return static_cast<std::int64_t>(integral);
}

Multiples multiples_inside(double lo, double hi, double step) noexcept {
  std::int64_t first = saturated_index(std::ceil(lo / step));
  std::int64_t last = saturated_index(std::floor(hi / step));
  const auto multiple = [step](std::int64_t i) noexcept {
    return static_cast<double>(i) * step;
  };
  if (multiple(first) < lo) {
    ++first;
  } else if (multiple(first - 1) >= lo) {
    --first;
  }
  if (multiple(last) > hi) {
    --last;
  } else if (multiple(last + 1) <= hi) {
    ++last;
  }
  return {.first = first, .last = last};
}

// The step of value_ticks (see its comment), over the candidates from the
// power of ten just below the smallest step the rule can allow.
Step choose_step(PlotRange range, std::size_t intervals) noexcept {
  const double lo = range.min();
  const double hi = range.max();
  const double size = std::max(std::abs(lo), std::abs(hi));
  const double least = step_ulps * ulp(size);
  const auto allowed = static_cast<double>(std::max<std::size_t>(intervals, 1));
  // No step below width / allowed can meet the rule; halved, as the width
  // may exceed the largest double.
  const double half_width = (hi / 2.0) - (lo / 2.0);
  const double target =
      std::max(finite_or_limit(half_width / allowed * 2.0), least);
  Step fallback{.value = largest, .decimals = 0};
  for (int k = std::max(decimal_exponent(target) - 1, lowest_exponent);
       k <= highest_exponent; ++k) {
    const double power = power_of_ten(k);
    for (const Mantissa& m : mantissas) {
      const double step = m.value * power;
      if (not core::is_finite(step)) {
        return fallback;
      }
      const Step candidate{
          .value = step,
          .decimals = std::clamp(m.extra_decimals - k, 0, max_tick_decimals)};
      if (step < least) {
        continue;
      }
      const double spanned = std::ceil(hi / step) - std::floor(lo / step);
      // Past the magnitude every larger step spans the same: stop there.
      if (spanned <= allowed or step > size) {
        return candidate;
      }
      fallback = candidate;
    }
  }
  return fallback;
}

}  // namespace

ValueTicks value_ticks(PlotRange range, TickSpace space) noexcept {
  const Step step = choose_step(range, tick_intervals(space));
  const Multiples m = multiples_inside(range.min(), range.max(), step.value);
  const std::size_t count =
      m.last < m.first ? 0 : static_cast<std::size_t>(m.last - m.first) + 1;
  return ValueTicks{ValueTicks::Fields{.step = step.value,
                                       .first = m.first,
                                       .count = count,
                                       .decimals = step.decimals}};
}

}  // namespace mov::view
