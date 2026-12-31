// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <optional>

#include "mov/core/units.hpp"

namespace mov::view {

/// How far a gauge can be from a run's station that it is compared with, in
/// whole meters: min to max.
class PairingTolerance {
 public:
  static constexpr std::int32_t min = 1;
  static constexpr std::int32_t max = 10'000;

  /// nullopt outside min to max.
  [[nodiscard]] static constexpr std::optional<PairingTolerance> make(
      std::int64_t meters) noexcept {
    return meters < min or meters > max
               ? std::nullopt
               : std::optional{
                     PairingTolerance{static_cast<std::int32_t>(meters)}};
  }
  /// The one until the user has another.
  [[nodiscard]] static constexpr PairingTolerance standard() noexcept {
    return PairingTolerance{100};
  }

  [[nodiscard]] constexpr std::int32_t meters() const noexcept {
    return meters_;
  }
  [[nodiscard]] constexpr core::Length length() const noexcept {
    return core::Length::in(meters_, core::LengthUnit::meter);
  }
  friend constexpr bool operator==(PairingTolerance,
                                   PairingTolerance) = default;

 private:
  explicit constexpr PairingTolerance(std::int32_t meters) noexcept
      : meters_{meters} {}

  std::int32_t meters_;
};

}  // namespace mov::view
