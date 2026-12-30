// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <tuple>
#include <variant>

#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"

/// The breaks of error classes while the user edits them, and as they are
/// written. The user's word for a break is "limit".
namespace mov::view {

/// A limit the user typed over.
struct TypedLimit {
  /// As it was typed.
  std::string text;
  /// The number it is, in the limits' unit; nullopt for what is no number.
  std::optional<double> number;
  friend bool operator==(const TypedLimit&, const TypedLimit&) = default;
};

/// A break that was not touched keeps its exact value, of which a field shows
/// fewer digits; it is never read back from what the field shows.
using ClassLimit = std::variant<core::Length, TypedLimit>;

/// The seven limits as entered, right or wrong, and the unit they are in: that
/// of the heights in the marks' file.
struct ClassLimits {
  static constexpr std::size_t count =
      std::tuple_size_v<core::ErrorClasses::Breaks>;

  core::MarkUnit unit;
  std::array<ClassLimit, count> limits;
  friend bool operator==(const ClassLimits&, const ClassLimits&) = default;
};

/// The breaks of `classes`, none of them touched.
[[nodiscard]] ClassLimits limits_of(const core::ErrorClasses& classes,
                                    core::MarkUnit unit);

/// The first limit that cannot be right.
struct LimitProblem {
  enum class Why : std::uint8_t {
    no_number,
    /// Beyond any height, so it splits nothing.
    too_large,
    /// Not above the limit before it.
    not_rising,
  };
  std::size_t at;
  Why why;
  friend constexpr bool operator==(const LimitProblem&,
                                   const LimitProblem&) = default;
};

/// The classes that `limits` make. A limit that is no height is told before one
/// that does not rise.
[[nodiscard]] std::expected<core::ErrorClasses, LimitProblem> classes_of(
    const ClassLimits& limits);

/// The fewest decimals, at least one, with which every break written in `unit`
/// is right to half a hundredth and no two read the same: 1 for the half
/// metres, 2 for the same in feet (-4.92, -3.28, ...). Never more than nine,
/// which keep apart what ErrorClasses does in metres.
[[nodiscard]] int break_decimals(const core::ErrorClasses& classes,
                                 core::LengthUnit unit);

}  // namespace mov::view
