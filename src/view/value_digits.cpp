// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/value_digits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>
#include <variant>

#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/view/value_axis.hpp"

namespace mov::view {
namespace {

/// The powers of ten that a double holds exactly.
constexpr std::array<double, 23> powers{
    1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
    1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
constexpr int most_decimals = static_cast<int>(powers.size()) - 1;

[[nodiscard]] double power(int decimals) {
  return powers[static_cast<std::size_t>(decimals)];
}

[[nodiscard]] bool is_float(double value) {
  return std::abs(value) <=
             static_cast<double>(std::numeric_limits<float>::max()) and
         static_cast<double>(static_cast<float>(value)) == value;
}

/// How far off a value of a series may be from the decimal it stands for.
struct Rounding {
  /// All values are floats, each off by half its last bit at most; else by
  /// what a few operations on numbers up to `largest` leave.
  bool floats;
  double largest;

  [[nodiscard]] double of(double value) const {
    constexpr double half_a_float_bit = 0x1p-24;
    constexpr double operations = 1e-12;
    return floats ? std::abs(value) * half_a_float_bit : largest * operations;
  }
};

/// Whether `value` is a number of `decimals` decimals.
[[nodiscard]] bool fits(double value, int decimals, const Rounding& rounding) {
  // Of a unit in the last decimal: above it, nothing would be told apart.
  constexpr double most = 0.5;
  const double scaled_value = value * power(decimals);
  return std::abs(scaled_value - std::round(scaled_value)) <=
         std::min(rounding.of(value) * power(decimals), most);
}

/// The most decimals a value of the series can be read with: ten digits from
/// the first of the largest one on. A float runs out of digits by itself.
[[nodiscard]] int decimals_to_try(const Rounding& rounding) {
  constexpr double ten_digits = 1e10;
  int decimals = most_decimals;
  while (not rounding.floats and decimals > 0 and
         rounding.largest * power(decimals) >= ten_digits) {
    --decimals;
  }
  return decimals;
}

[[nodiscard]] constexpr int decimals_in(core::LengthUnit unit) noexcept {
  switch (unit) {
    case core::LengthUnit::foot:
    case core::LengthUnit::inch:
      return 2;
    case core::LengthUnit::meter:
    case core::LengthUnit::kilometer:
    case core::LengthUnit::statute_mile:
    case core::LengthUnit::nautical_mile:
      break;
  }
  return 3;
}
[[nodiscard]] constexpr int decimals_in(core::PressureUnit unit) noexcept {
  switch (unit) {
    case core::PressureUnit::newton_per_square_meter:
      return 0;
    case core::PressureUnit::meter_of_water:
      return 3;
    case core::PressureUnit::hectopascal:
    case core::PressureUnit::millibar:
      break;
  }
  return 1;
}
[[nodiscard]] constexpr int decimals_in(core::DischargeUnit unit) noexcept {
  return unit == core::DischargeUnit::cubic_foot_per_second ? 1 : 2;
}
[[nodiscard]] constexpr int decimals_in(core::ConductivityUnit unit) noexcept {
  switch (unit) {
    case core::ConductivityUnit::siemens_per_meter:
      return 3;
    case core::ConductivityUnit::microsiemens_per_centimeter:
      return 0;
    case core::ConductivityUnit::millisiemens_per_centimeter:
      break;
  }
  return 2;
}

/// `digits` once `value` counts too, which is read with `most` decimals at
/// most.
[[nodiscard]] ValueDigits with_value(ValueDigits digits, double value, int most,
                                     const Rounding& rounding) {
  int decimals = digits.decimals;
  while (decimals <= most and not fits(value, decimals, rounding)) {
    ++decimals;
  }
  if (decimals <= most) {
    digits.decimals = decimals;
  } else {
    digits.computed = true;
  }
  return digits;
}

}  // namespace

ValueDigits digits_of(const core::TimeSeries& s) {
  Rounding rounding{.floats = true, .largest = 0.0};
  for (const core::Sample& sample : s.samples()) {
    if (const auto value = sample.value()) {
      rounding.floats = rounding.floats and is_float(*value);
      rounding.largest = std::max(rounding.largest, std::abs(*value));
    }
  }
  const int most = decimals_to_try(rounding);
  ValueDigits out{.decimals = 0, .computed = false};
  for (const core::Sample& sample : s.samples()) {
    if (const auto value = sample.value()) {
      out = with_value(out, *value, most, rounding);
    }
  }
  return out;
}

ValueDigits digits_of(double value) {
  const Rounding rounding{.floats = is_float(value),
                          .largest = std::abs(value)};
  return with_value({.decimals = 0, .computed = false}, value,
                    decimals_to_try(rounding), rounding);
}

ValueDigits scaled(ValueDigits digits, double scale) noexcept {
  // Not one more for the rounding of a scale that is a power of ten.
  constexpr double slack = 1e-9;
  const double decimals =
      std::ceil(digits.decimals - std::log10(scale) - slack);
  return {.decimals = static_cast<int>(
              std::clamp(decimals, 0.0, static_cast<double>(most_decimals))),
          .computed = digits.computed};
}

ValueDigits finer(ValueDigits a, ValueDigits b) noexcept {
  return {.decimals = std::max(a.decimals, b.decimals),
          .computed = a.computed or b.computed};
}

LabelNotation notation_over(core::ValueRange range) {
  constexpr TickSpace panel{.extent_px = 140.0, .min_spacing_px = 24.0};
  return value_notation(
      value_ticks(autoscale(range).value_or(PlotRange::initial()), panel));
}

LabelNotation notation_of(ValueDigits digits,
                          const std::optional<core::ValueRange>& whole) {
  if (not whole) {
    return FixedNotation{.decimals = digits.decimals};
  }
  const double largest = std::max(std::abs(whole->min), std::abs(whole->max));
  const LabelNotation over = notation_over(*whole);
  if (largest >= scientific_magnitude) {
    return over;
  }
  if (digits.decimals > max_value_decimals) {
    const int exponent = static_cast<int>(std::floor(std::log10(largest)));
    const ScientificNotation own{
        .exponent = exponent,
        .significant = std::clamp(exponent + 1 + digits.decimals, 1,
                                  max_significant_digits)};
    return digits.computed ? refined(own, over) : own;
  }
  if (not digits.computed) {
    return FixedNotation{.decimals = digits.decimals};
  }
  return refined(over, FixedNotation{.decimals = digits.decimals});
}

int display_decimals(const std::optional<core::Unit>& unit) {
  constexpr int not_known = 3;
  if (not unit) {
    return not_known;
  }
  return std::visit(
      core::Overloaded{[](core::SpeedUnit) { return 2; },
                       [](core::TemperatureUnit) { return 2; },
                       [](const core::OtherUnit& other) {
                         return other.symbol() == "degree" ? 1 : not_known;
                       },
                       [](auto family) { return decimals_in(family); }},
      *unit);
}

ValueDigits file_digits(ValueDigits as_read,
                        const std::optional<core::Unit>& unit) {
  const int most = display_decimals(unit);
  return as_read.computed or as_read.decimals > most
             ? ValueDigits{.decimals = most, .computed = true}
             : as_read;
}

ValueDigits adjusted_digits(ValueDigits as_read, const core::SeriesMeta& meta,
                            const core::ColumnSettings& settings) {
  if (settings.scale) {
    as_read = {.decimals = scaled(as_read, std::abs(*settings.scale)).decimals,
               .computed = true};
  }
  if (not settings.shift) {
    return as_read;
  }
  const auto digits_in = [](core::Length by, core::LengthUnit entered,
                            core::LengthUnit shown) {
    return scaled(digits_of(by.as(entered)),
                  core::conversion(entered, shown).scale);
  };
  const auto of_length = [&](core::Length by) {
    const core::SeriesMeta stated = core::stated_meta(meta, settings.stated);
    // A height has a unit of length (is_height).
    const core::LengthUnit shown = std::get<core::LengthUnit>(*stated.unit());
    return std::ranges::min(
        digits_in(by, core::LengthUnit::meter, shown),
        digits_in(by, core::LengthUnit::foot, shown), {},
        [](ValueDigits d) { return std::pair{d.computed, d.decimals}; });
  };
  return finer(
      as_read,
      std::visit(
          core::Overloaded{
              [&](const core::Raise& raise) { return of_length(raise.by); },
              [&](const core::Rebase& rebase) { return of_length(rebase.by); },
              [](const core::PlainOffset& offset) {
                return digits_of(offset.by);
              }},
          *settings.shift));
}

}  // namespace mov::view
