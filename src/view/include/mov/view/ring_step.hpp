// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

/// How wide the ring of a project station is beside those of other layers at
/// the same position (docs/phase6-design.md section 2.2).
namespace mov::view {

/// A ring's place in a nest: the innermost is the first, as wide as a ring
/// that stands alone, and each later one goes around it.
class RingStep {
 public:
  /// The rings a nest shows at most.
  static constexpr std::size_t count = 3;
  /// Every step, the innermost first.
  static const std::array<RingStep, count> all;

  /// The first step.
  constexpr RingStep() noexcept = default;

  /// The step at `index`; nullopt from count on.
  [[nodiscard]] static constexpr std::optional<RingStep> make(
      std::size_t index) noexcept {
    if (index >= count) {
      return std::nullopt;
    }
    return RingStep{static_cast<std::uint8_t>(index)};
  }

  [[nodiscard]] constexpr std::size_t index() const noexcept { return index_; }

  friend constexpr auto operator<=>(RingStep, RingStep) = default;

 private:
  explicit constexpr RingStep(std::uint8_t index) noexcept : index_{index} {}

  std::uint8_t index_{0};
};

// Outside the class: inside it the type is not complete yet.
inline constexpr std::array<RingStep, RingStep::count> RingStep::all{
    RingStep{0}, RingStep{1}, RingStep{2}};

/// A project station's ring.
struct RingPlace {
  /// nullopt: it is not drawn, since RingStep::count later layers have a
  /// station here.
  std::optional<RingStep> step{RingStep{}};
  /// The widest ring drawn at its position: what the rings of hover and
  /// selection go around.
  RingStep widest{};
  friend constexpr bool operator==(const RingPlace&,
                                   const RingPlace&) = default;
};

/// The rings of a layer's stations, by the station's position in the layer;
/// empty when each of them stands alone, with the first ring.
using LayerRings = std::vector<RingPlace>;

/// The ring of `station` of a layer with `rings`.
[[nodiscard]] constexpr RingPlace ring_of(std::span<const RingPlace> rings,
                                          std::uint32_t station) noexcept {
  return rings.empty() ? RingPlace{} : rings[station];
}

}  // namespace mov::view
