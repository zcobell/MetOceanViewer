// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/civil_time.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace mov::view {

namespace {

using std::chrono::minutes;

constexpr std::array<std::string_view, 12> month_names{
    "January", "February", "March",     "April",   "May",      "June",
    "July",    "August",   "September", "October", "November", "December"};

/// The shortest prefix that names a month ("Dec").
constexpr std::size_t short_month = 3;

[[nodiscard]] constexpr char lower(char c) noexcept {
  return c >= 'A' and c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] constexpr bool is_digit(char c) noexcept {
  return c >= '0' and c <= '9';
}

[[nodiscard]] constexpr bool is_letter(char c) noexcept {
  return (c >= 'a' and c <= 'z') or (c >= 'A' and c <= 'Z');
}

/// What is left of the text to read.
class Cursor {
 public:
  explicit constexpr Cursor(std::string_view text) noexcept : rest_{text} {}

  [[nodiscard]] constexpr bool done() const noexcept { return rest_.empty(); }

  constexpr void skip_spaces() noexcept {
    while (not rest_.empty() and rest_.front() == ' ') {
      rest_.remove_prefix(1);
    }
  }

  /// Takes `c` if it comes next.
  constexpr bool take(char c) noexcept {
    if (rest_.starts_with(c)) {
      rest_.remove_prefix(1);
      return true;
    }
    return false;
  }

  /// A number of 1 to `max_digits` digits.
  std::optional<int> number(std::size_t max_digits) noexcept {
    const auto end = std::ranges::find_if_not(rest_, is_digit);
    const auto digits = static_cast<std::size_t>(end - rest_.begin());
    if (digits == 0 or digits > max_digits) {
      return std::nullopt;
    }
    int value = 0;
    const std::string_view number = rest_.substr(0, digits);
    std::from_chars(number.data(), number.data() + number.size(), value);
    rest_.remove_prefix(digits);
    return value;
  }

  /// A year: exactly four digits.
  std::optional<int> year() noexcept {
    constexpr std::size_t year_digits = 4;
    return std::cmp_equal(
               std::ranges::find_if_not(rest_, is_digit) - rest_.begin(),
               year_digits)
               ? number(year_digits)
               : std::nullopt;
  }

  /// A run of letters.
  constexpr std::string_view word() noexcept {
    const auto end = std::ranges::find_if_not(rest_, is_letter);
    const std::string_view w{rest_.begin(), end};
    rest_.remove_prefix(w.size());
    return w;
  }

 private:
  std::string_view rest_;
};

/// The month a name or its first three letters or more names.
[[nodiscard]] std::optional<unsigned> month_of(std::string_view word) {
  if (word.size() < short_month) {
    return std::nullopt;
  }
  const auto found =
      std::ranges::find_if(month_names, [word](std::string_view name) {
        return word.size() <= name.size() and
               std::ranges::equal(word, name.substr(0, word.size()), {}, lower,
                                  lower);
      });
  return found != month_names.end()
             ? std::optional{static_cast<unsigned>(found -
                                                   month_names.begin()) +
                             1}
             : std::nullopt;
}

/// "HH:MM" at the cursor, or midnight at the end of the text.
[[nodiscard]] std::optional<minutes> time_of_day(Cursor& in) {
  in.skip_spaces();
  if (in.done()) {
    return minutes{0};
  }
  const auto hour = in.number(2);
  if (not hour or not in.take(':')) {
    return std::nullopt;
  }
  const auto minute = in.number(2);
  in.skip_spaces();
  constexpr int hours_per_day = 24;
  constexpr int minutes_per_hour = 60;
  if (not minute or not in.done() or *hour >= hours_per_day or
      *minute >= minutes_per_hour) {
    return std::nullopt;
  }
  return std::chrono::hours{*hour} + minutes{*minute};
}

[[nodiscard]] std::optional<WallTime> civil(int year, unsigned month,
                                            unsigned day,
                                            std::optional<minutes> time) {
  const std::chrono::year_month_day date{std::chrono::year{year},
                                         std::chrono::month{month},
                                         std::chrono::day{day}};
  if (not date.ok() or not time) {
    return std::nullopt;
  }
  return WallTime{.date = date, .time_of_day = *time};
}

/// "2026-12-19", then " 21:12" or "T21:12" or nothing.
[[nodiscard]] std::optional<WallTime> iso(Cursor& in) {
  const auto year = in.year();
  if (not year or not in.take('-')) {
    return std::nullopt;
  }
  const auto month = in.number(2);
  if (not month or not in.take('-')) {
    return std::nullopt;
  }
  const auto day = in.number(2);
  if (not day) {
    return std::nullopt;
  }
  if (in.take('T')) {
    in.skip_spaces();
    if (in.done()) {
      return std::nullopt;
    }
  }
  return civil(*year, static_cast<unsigned>(*month),
               static_cast<unsigned>(*day), time_of_day(in));
}

/// "Dec 19, 2026", then " 21:12" or nothing.
[[nodiscard]] std::optional<WallTime> named(Cursor& in) {
  const auto month = month_of(in.word());
  in.skip_spaces();
  const auto day = in.number(2);
  static_cast<void>(in.take(','));
  in.skip_spaces();
  const auto year = in.year();
  if (not month or not day or not year) {
    return std::nullopt;
  }
  return civil(*year, *month, static_cast<unsigned>(*day), time_of_day(in));
}

}  // namespace

std::optional<WallTime> parse_civil_time(std::string_view text) {
  Cursor in{text};
  in.skip_spaces();
  if (in.done()) {
    return std::nullopt;
  }
  return is_digit(text.substr(text.find_first_not_of(' ')).front()) ? iso(in)
                                                                    : named(in);
}

std::string format_civil_time(const WallTime& time) {
  const auto hours =
      std::chrono::duration_cast<std::chrono::hours>(time.time_of_day);
  return std::format(
      "{} {}, {:04} {:02}:{:02}",
      month_names[static_cast<unsigned>(time.date.month()) - 1].substr(
          0, short_month),
      static_cast<unsigned>(time.date.day()),
      static_cast<int>(time.date.year()), hours.count(),
      (time.time_of_day - hours).count());
}

}  // namespace mov::view
