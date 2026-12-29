// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "session_series.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "../session_text.hpp"
#include "mov/core/cancelled.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station_table.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "session_decode.hpp"

namespace mov::io::detail::session {

namespace {

constexpr std::size_t values_per_poll = std::size_t{1} << 16;

[[nodiscard]] constexpr bool is_digit(char c) noexcept {
  return c >= '0' and c <= '9';
}

// Where the digits end that `text` has from `at` on.
[[nodiscard]] constexpr std::size_t digits_end(std::string_view text,
                                               std::size_t at) noexcept {
  const std::string_view rest = text.substr(at);
  return at + static_cast<std::size_t>(
                  std::ranges::find_if_not(rest, is_digit) - rest.begin());
}

[[nodiscard]] constexpr bool has_any_at(std::string_view text, std::size_t at,
                                        std::string_view chars) noexcept {
  return at < text.size() and chars.contains(text[at]);
}

// The JSON number that `text` starts with (RFC 8259, section 6); empty for
// none. parse_double takes more than JSON has: "+1", "01", ".5" and "1.".
[[nodiscard]] constexpr std::string_view json_number(
    std::string_view text) noexcept {
  const std::size_t start = text.starts_with('-') ? 1 : 0;
  std::size_t end =
      has_any_at(text, start, "0") ? start + 1 : digits_end(text, start);
  if (end == start) {
    return {};
  }
  if (has_any_at(text, end, ".")) {
    const std::size_t fraction = end + 1;
    end = digits_end(text, fraction);
    if (end == fraction) {
      return {};
    }
  }
  if (has_any_at(text, end, "eE")) {
    const std::size_t exponent =
        end + (has_any_at(text, end + 1, "+-") ? 2 : 1);
    end = digits_end(text, exponent);
    if (end == exponent) {
      return {};
    }
  }
  return text.substr(0, end);
}
static_assert(json_number("-1.25e-3,") == "-1.25e-3" and
              json_number("0.5]") == "0.5" and json_number("10") == "10" and
              json_number("01") == "0" and json_number("-").empty() and
              json_number("+1").empty() and json_number(".5").empty() and
              json_number("1.").empty() and json_number("1e").empty() and
              json_number("1e+").empty() and json_number("").empty());

// Takes the text piece by piece, from its start.
class Scanner {
 public:
  explicit Scanner(std::string_view text) : rest_{text} {}

  [[nodiscard]] std::string_view rest() const noexcept { return rest_; }

  // Whether `literal` comes next; it is taken then.
  [[nodiscard]] bool take(std::string_view literal) {
    if (not rest_.starts_with(literal)) {
      return false;
    }
    rest_.remove_prefix(literal.size());
    return true;
  }

  // Whether `literal` and then a count or a place come next, up to what the
  // parser takes for one; they are taken then, and `n` is the number. Else
  // nothing is taken, `literal` neither.
  [[nodiscard]] bool take(std::string_view literal, std::size_t& n) {
    if (not rest_.starts_with(literal)) {
      return false;
    }
    const std::string_view number = rest_.substr(literal.size());
    const std::string_view digits = number.substr(0, digits_end(number, 0));
    std::uint32_t read = 0;
    const auto result =
        std::from_chars(digits.data(), digits.data() + digits.size(), read);
    const bool is_json = digits.size() == 1 or not digits.starts_with('0');
    if (result.ec != std::errc{} or not is_json or
        read == std::numeric_limits<std::uint32_t>::max()) {
      return false;
    }
    rest_ = number.substr(digits.size());
    n = read;
    return true;
  }

  // Whether a value comes next; it is taken then, and put behind `samples`.
  [[nodiscard]] bool take_sample(std::vector<core::Sample>& samples) {
    if (take("null")) {
      samples.emplace_back();
      return true;
    }
    const std::string_view text = json_number(rest_);
    const auto value = parse_double(text);
    if (not value or
        not(std::isnormal(*value) or text == "0" or text == "-0.0")) {
      return false;
    }
    rest_.remove_prefix(text.size());
    samples.push_back(core::finite_or_missing(*value));
    return true;
  }

 private:
  std::string_view rest_;
};

[[nodiscard]] std::optional<DataOwner> owner_in(Scanner& text) {
  std::size_t column = 0;
  if (std::size_t answer = 0; text.take(R"("answer":)", answer)) {
    if (not text.take(R"(,"column":)", column)) {
      return std::nullopt;
    }
    return ColumnOfAnswer{.answer = AnswerInFile{answer},
                          .column = core::ColumnIndex{column}};
  }
  std::size_t layer = 0;
  std::size_t station = 0;
  if (not text.take(R"("layer":)", layer) or
      not text.take(R"(,"station":)", station) or
      not text.take(R"(,"column":)", column)) {
    return std::nullopt;
  }
  return ColumnOfLayer{.layer = LayerInFile{layer},
                       .station = core::StationIndex{station},
                       .column = core::ColumnIndex{column}};
}

// How many values an array has whose text goes on with `rest`: they are
// counted before they are made.
[[nodiscard]] std::size_t count_values(std::string_view rest) {
  const std::string_view values = rest.substr(0, rest.find(']'));
  return values.empty()
             ? 0
             : static_cast<std::size_t>(std::ranges::count(values, ',')) + 1;
}

// `count` values, and the bracket after them.
[[nodiscard]] std::expected<std::optional<std::vector<core::Sample>>,
                            core::Cancelled>
take_values(Scanner& text, std::size_t count, const StopToken& stop) {
  std::vector<core::Sample> samples;
  samples.reserve(count);
  // A loop with a word: each value starts where the last one ends.
  while (samples.size() < count) {
    if (samples.size() % values_per_poll == 0 and stop.stop_requested()) {
      return std::unexpected{core::Cancelled{}};
    }
    if (not(samples.empty() or text.take(",")) or
        not text.take_sample(samples)) {
      return std::nullopt;
    }
  }
  return text.take("]") ? std::optional{std::move(samples)} : std::nullopt;
}

// `[[first,count],…]`: makes those samples dry; false where the parser has to
// look at it.
[[nodiscard]] bool take_dry(Scanner& text, std::span<core::Sample> samples) {
  if (not text.take("[")) {
    return false;
  }
  std::size_t end = 0;
  // A loop with a word: where a run may start depends on the one before.
  do {
    std::size_t first = 0;
    std::size_t count = 0;
    if (not text.take("[", first) or not text.take(",", count) or
        not text.take("]") or first < end or first >= samples.size() or
        count == 0 or count > samples.size() - first) {
      return false;
    }
    const auto run = samples.subspan(first, count);
    if (not std::ranges::all_of(run, &core::Sample::is_missing)) {
      return false;
    }
    std::ranges::fill(run, core::Sample{core::Dry{}});
    end = first + count;
  } while (text.take(","));
  return text.take("]");
}

}  // namespace

std::expected<std::optional<DataLine>, core::Cancelled> series_as_written(
    std::string_view line, MemoryBudget& budget, const StopToken& stop) {
  Scanner text{line};
  if (not text.take(R"({"series":{)")) {
    return std::nullopt;
  }
  const auto owner = owner_in(text);
  std::size_t axis = 0;
  if (not owner or not text.take(R"(,"axis":)", axis) or
      not text.take(R"(,"value":[)")) {
    return std::nullopt;
  }
  const std::size_t count = count_values(text.rest());
  MemoryBudget left = budget;
  if (count > session_limits::values or not left.take(1, series_bytes) or
      not left.take(count, value_bytes)) {
    return std::nullopt;
  }
  auto samples = take_values(text, count, stop);
  if (not samples) {
    return std::unexpected{samples.error()};
  }
  if (not *samples or
      (text.take(R"(,"dry":)") and not take_dry(text, **samples)) or
      text.rest() != "}}") {
    return std::nullopt;
  }
  budget = left;
  return DataLine{
      .owner = *owner,
      .data = SeriesLine{.axis = axis, .samples = **std::move(samples)}};
}

}  // namespace mov::io::detail::session
