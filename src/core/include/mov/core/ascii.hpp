// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cassert>
#include <concepts>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// ASCII-only character and text helpers, constexpr and independent of the C
// and C++ locales (std::isspace, std::isdigit and std::tolower read the global
// C locale). A byte outside ASCII is never a space, digit or letter, and case
// folding leaves it alone, so UTF-8 text passes through unchanged.

namespace mov::core::ascii {

/// Space, tab, CR, LF, VT or FF.
[[nodiscard]] constexpr bool is_space(char c) noexcept {
  return c == ' ' or c == '\t' or c == '\n' or c == '\r' or c == '\v' or
         c == '\f';
}

/// 0-9.
[[nodiscard]] constexpr bool is_digit(char c) noexcept {
  return c >= '0' and c <= '9';
}

/// The most digits decode_decimal takes: 999,999,999 fits an int.
inline constexpr std::size_t max_decimal_digits = 9;

/// The value of a run of decimal digits ("" is 0); the one place a digit run
/// becomes a number. Preconditions (asserted): every byte is a digit, which
/// the caller checks first (`std::ranges::all_of(digits, is_digit)`), and
/// there are at most max_decimal_digits of them, so the value cannot
/// overflow.
[[nodiscard]] constexpr int decode_decimal(std::string_view digits) noexcept {
  assert(digits.size() <= max_decimal_digits);
  int value = 0;
  for (const char c : digits) {
    assert(is_digit(c));
    value = (value * 10) + (c - '0');
  }
  return value;
}

/// A-Z or a-z.
[[nodiscard]] constexpr bool is_alpha(char c) noexcept {
  return (c >= 'A' and c <= 'Z') or (c >= 'a' and c <= 'z');
}

/// A letter or a digit.
[[nodiscard]] constexpr bool is_alnum(char c) noexcept {
  return is_alpha(c) or is_digit(c);
}

[[nodiscard]] constexpr char to_lower(char c) noexcept {
  return (c >= 'A' and c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] constexpr char to_upper(char c) noexcept {
  return (c >= 'a' and c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

/// `text` without the leading and trailing characters that `drops` names.
/// Not an overload of trim, which is passed to functions by its name.
template <std::predicate<char> Drops>
[[nodiscard]] constexpr std::string_view trim_if(std::string_view text,
                                                 Drops drops) noexcept {
  while (not text.empty() and drops(text.front())) {
    text.remove_prefix(1);
  }
  while (not text.empty() and drops(text.back())) {
    text.remove_suffix(1);
  }
  return text;
}

/// `text` without leading and trailing whitespace.
[[nodiscard]] constexpr std::string_view trim(std::string_view text) noexcept {
  return trim_if(text, is_space);
}

/// The primitive behind every reader of words: skips the separators at the
/// start of `rest`, returns the run of other characters after them as a view,
/// and moves `rest` past that run; nullopt when only separators remain. The
/// words of "a,b;c" with `is_separator` true for ',' and ';'. Runs of
/// separators count as one, so no empty word comes back.
template <std::predicate<char> IsSeparator>
[[nodiscard]] constexpr std::optional<std::string_view> next_word(
    std::string_view& rest, IsSeparator is_separator) noexcept {
  const auto first = std::ranges::find_if_not(rest, is_separator);
  rest.remove_prefix(static_cast<std::size_t>(first - rest.begin()));
  if (rest.empty()) {
    return std::nullopt;
  }
  const auto end_of_word = std::ranges::find_if(rest, is_separator);
  const auto length = static_cast<std::size_t>(end_of_word - rest.begin());
  const std::string_view word = rest.substr(0, length);
  rest.remove_prefix(length);
  return word;
}

/// The next word between white space.
[[nodiscard]] constexpr std::optional<std::string_view> next_word(
    std::string_view& rest) noexcept {
  return next_word(rest, is_space);
}

/// The words of `text` between separators (next_word) with one space between
/// neighbors: every run of separators collapsed, none at the ends.
template <std::predicate<char> IsSeparator>
[[nodiscard]] constexpr std::string collapsed(std::string_view text,
                                              IsSeparator is_separator) {
  std::string out;
  out.reserve(text.size());
  while (const auto word = next_word(text, is_separator)) {
    if (not out.empty()) {  // no word is empty
      out += ' ';
    }
    out += *word;
  }
  return out;
}

/// The same between white space: trimmed, and each inner run of it one space.
[[nodiscard]] constexpr std::string collapsed(std::string_view text) {
  return collapsed(text, is_space);
}

/// Equal ignoring ASCII case; a non-ASCII byte must match exactly.
[[nodiscard]] constexpr bool equal_ignore_case(std::string_view a,
                                               std::string_view b) noexcept {
  return std::ranges::equal(
      a, b, [](char x, char y) noexcept { return to_lower(x) == to_lower(y); });
}

}  // namespace mov::core::ascii
