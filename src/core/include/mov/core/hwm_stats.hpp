// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <variant>

#include "mov/core/hwm.hpp"
#include "mov/core/pair_moments.hpp"
#include "mov/core/units.hpp"

// Statistics of a model against surveyed high-water marks: a linear fit of
// modeled (y) on observed (x), its R^2, and the mean and spread of the error
// e = y - x. Dry marks are left out; a set with no wet mark has no statistics.
// Everything is computed in meters, so a slope or R^2 does not depend on the
// unit of the file.

namespace mov::core {

/// The PairMoments of the wet marks, x = observed, y = modeled and
/// e = y - x (meters, meters squared), plus how many marks were looked at.
///
/// A monoid, as PairMoments is: the identity is the default Moments (nothing
/// seen). A dry mark is {seen = 1, wet = no pairs}: it joins like any other,
/// changes only `seen`, and leaves the wet moments bit for bit as they were
/// (so `seen >= n` cannot be violated). The order of a fold is part of the
/// result, to the last digits: wet_moments folds left to right.
class Moments {
 public:
  constexpr Moments() noexcept = default;  // the identity: nothing seen

  /// One observation; for a dry mark, the wet-free {seen = 1} (a null object,
  /// so a fold needs no `if`).
  [[nodiscard]] static constexpr Moments of(const HighWaterMark& h) noexcept {
    const Wet* wet = std::get_if<Wet>(&h.modeled);
    if (wet == nullptr) {
      return Moments{1, PairMoments{}};
    }
    return Moments{
        1, PairMoments::of({.x = h.observed.as(LengthUnit::meter),
                            .y = wet->elevation.as(LengthUnit::meter)})};
  }

  [[nodiscard]] friend constexpr Moments operator+(const Moments& a,
                                                   const Moments& b) noexcept {
    return Moments{a.seen_ + b.seen_, a.wet_ + b.wet_};
  }

  /// Marks folded in, wet or dry.
  [[nodiscard]] constexpr std::size_t seen() const noexcept { return seen_; }
  /// The moments of the wet ones; wet().n() is their number.
  [[nodiscard]] constexpr const PairMoments& wet() const& noexcept {
    return wet_;
  }
  [[nodiscard]] constexpr PairMoments wet() const&& noexcept { return wet_; }

  /// Bit-for-bit, as PairMoments compares.
  friend constexpr bool operator==(const Moments&, const Moments&) = default;

 private:
  constexpr Moments(std::size_t seen, const PairMoments& wet) noexcept
      : seen_{seen}, wet_{wet} {}

  std::size_t seen_{0};
  PairMoments wet_;
};

/// The moments of the marks, folded left to right in the order given.
///
/// std::accumulate is an ordered fold: result = result + of(mark), starting
/// from the identity. std::reduce and std::transform_reduce may regroup and
/// reorder the operands; the join is only approximately associative, so they
/// would make the last digits depend on the implementation and the thread
/// count. (A parallel reduction would need a deliberate, fixed tree.)
[[nodiscard]] constexpr Moments wet_moments(
    std::span<const HighWaterMark> marks) noexcept {
  const auto each = marks | std::views::transform(Moments::of);
  return std::accumulate(each.begin(), each.end(), Moments{}, std::plus{});
}

/// Which line to fit. A named choice, never a bool: v4 passed a checkbox
/// pointer that always converted to true, so every fit went through the
/// origin whatever the user chose.
enum class Intercept : std::uint8_t { free, through_origin };

/// How many standard deviations of the error the band of a plot reaches each
/// way from the mean error.
enum class MarkBand : std::uint8_t { one = 1, two = 2, three = 3 };

/// y = slope * x.
struct ThroughOrigin {
  double slope;
  friend constexpr bool operator==(const ThroughOrigin&,
                                   const ThroughOrigin&) = default;
};
/// y = slope * x + intercept.
struct Free {
  double slope;
  Length intercept;
  friend constexpr bool operator==(const Free&, const Free&) = default;
};
/// The fit that was computed. Its alternative is the Intercept that was asked
/// for, so a through-origin result has no intercept to misread.
using LinearFit = std::variant<ThroughOrigin, Free>;

struct HwmStats {
  std::size_t total;  ///< all marks, wet and dry (never less than `wet`)
  std::size_t wet;    ///< marks that went into the statistics
  LinearFit fit;      ///< the alternative matches the requested Intercept
  /// Free fit: the Pearson r^2. Through the origin: the uncentered
  /// 1 - SSres / sum(y^2), as R and statsmodels report it (v4 centered the
  /// denominator, which can make a good origin fit look negative). In [0, 1].
  /// nullopt when the fit has no degrees of freedom left (free fit with at
  /// most 2 wet marks, origin fit with 1: the line passes through the data
  /// exactly, and 1.0 would be a claim about nothing), or when the denominator
  /// is zero (all modeled values equal for the free fit, all zero for the
  /// origin fit).
  std::optional<double> r_squared;
  Length mean_error;  ///< mean of modeled - observed
  /// sqrt(sum (e - mean)^2 / (n - 1)), the sample standard deviation (v4
  /// divided by n). nullopt for a single wet mark.
  std::optional<Length> error_stddev;
  friend bool operator==(const HwmStats&, const HwmStats&) = default;
};

/// No mark is wet (also: no marks). `total` is how many there were, so the
/// message can say "all 12 marks are dry".
struct NoWetMarks {
  std::size_t total;
  friend constexpr bool operator==(const NoWetMarks&,
                                   const NoWetMarks&) = default;
};
/// A free fit needs two wet marks.
struct TooFewForFreeFit {
  std::size_t wet;
  friend constexpr bool operator==(const TooFewForFreeFit&,
                                   const TooFewForFreeFit&) = default;
};
/// Every observed value is the same (free fit) or zero (origin fit): the
/// slope has a zero denominator.
struct DegenerateObserved {
  friend constexpr bool operator==(DegenerateObserved,
                                   DegenerateObserved) = default;
};
/// Checked in this order: no wet marks, NonFiniteMoments (a mark held a
/// non-finite or enormous length, which marks from checked_elevation and
/// model_value cannot, or a number made from the moments overflowed), too few
/// for a free fit, degenerate observed.
using HwmStatsError = std::variant<NoWetMarks, NonFiniteMoments,
                                   TooFewForFreeFit, DegenerateObserved>;

/// Statistics from moments already folded; `total` is `marks.seen()`.
[[nodiscard]] std::expected<HwmStats, HwmStatsError> hwm_stats(
    const Moments& marks, Intercept mode) noexcept;

/// Statistics of the wet marks, with the requested fit. The marks are folded
/// in order, so the result is reproducible bit for bit.
[[nodiscard]] std::expected<HwmStats, HwmStatsError> hwm_stats(
    std::span<const HighWaterMark> marks, Intercept mode) noexcept;

}  // namespace mov::core
