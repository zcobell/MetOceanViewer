// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <concepts>
#include <functional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

// "Join with a separator" (intersperse, then concatenate), named once:
// views::join_with is not on the library floor (docs/core-design.md §1.1).

namespace mov::core {

/// Appends each element of `parts` to `out` through `emit(out, element)`,
/// with `sep` between neighbours (not before the first one, even when `out`
/// is not empty, and not after the last). An element that emits nothing
/// still gets its separators. `emit` writes in place, so a number needs no
/// temporary string: `[](std::string& o, int v) { std::format_to(
/// std::back_inserter(o), "{}", v); }`.
template <std::ranges::input_range R, class Emit>
  requires std::invocable<Emit&, std::string&,
                          std::ranges::range_reference_t<R>>
constexpr void append_joined(std::string& out, R&& parts, std::string_view sep,
                             Emit emit) {
  bool first = true;
  for (auto&& part : std::forward<R>(parts)) {
    if (not std::exchange(first, false)) {
      out += sep;
    }
    std::invoke(emit, out, std::forward<decltype(part)>(part));
  }
}

/// append_joined of text: each element is appended as it is, so ["", "a"]
/// with ", " appends ", a". Pass a view to join something projected, e.g.
/// `rows | std::views::transform(&Row::name)`.
template <std::ranges::input_range R>
  requires std::convertible_to<std::ranges::range_reference_t<R>,
                               std::string_view>
constexpr void append_joined(std::string& out, R&& parts,
                             std::string_view sep) {
  append_joined(out, std::forward<R>(parts), sep,
                [](std::string& o, std::string_view part) { o += part; });
}

/// The elements of `parts`, emitted with `emit`, with `sep` between
/// neighbours: append_joined into an empty string.
template <std::ranges::input_range R, class Emit>
  requires std::invocable<Emit&, std::string&,
                          std::ranges::range_reference_t<R>>
[[nodiscard]] constexpr std::string joined(R&& parts, std::string_view sep,
                                           Emit emit) {
  std::string out;
  append_joined(out, std::forward<R>(parts), sep, std::move(emit));
  return out;
}

/// The text elements of `parts` with `sep` between neighbours.
template <std::ranges::input_range R>
  requires std::convertible_to<std::ranges::range_reference_t<R>,
                               std::string_view>
[[nodiscard]] constexpr std::string joined(R&& parts, std::string_view sep) {
  std::string out;
  append_joined(out, std::forward<R>(parts), sep);
  return out;
}

}  // namespace mov::core
