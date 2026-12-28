// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// How every reader reports what it found: a FormatError, the failed result
// that carries an io::Error, the text of a warning or error subject, and the
// unit of a units text with its warning. Private to mov::io (public only
// because tests include it); no netCDF and no Qt, so the text readers use it
// as the netCDF ones do.

#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/enum_table.hpp"
#include "mov/core/units.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/warning.hpp"

namespace mov::io::detail {

/// A FormatError: `code` about `subject`, at `station` and `index` when the
/// failure has a place.
[[nodiscard]] FormatError format_error(
    FormatErrc code, std::string subject,
    std::optional<std::size_t> station = std::nullopt,
    std::optional<std::size_t> index = std::nullopt);

/// A failed result of any reader: `e`, a narrow error, lifted into io::Error.
/// The one spelling of a failure: `return fail(format_error(...));`.
template <class E>
[[nodiscard]] std::unexpected<Error> fail(E&& e) {
  return std::unexpected{lift<Error>(std::forward<E>(e))};
}

/// Text from a file as a warning or error subject: at most
/// ParseError::max_context_bytes, cut on a UTF-8 boundary.
[[nodiscard]] std::string subject_of(std::string_view text);

/// The unit of a units text (core::parse_unit: nullopt without text, or with
/// blank text), and `unrecognized_unit` when it is an OtherUnit the registry
/// does not use itself. The warning's subject is `text` as found
/// (subject_of), not the unit parse_unit made of it: what the user can search
/// the file for. The one rule of every reader; a reader with a word of its own
/// for no unit (IMEDS's "unknown") handles that word first.
[[nodiscard]] Read<std::optional<core::Unit>> parsed_unit(
    std::optional<std::string_view> text);

/// A row of a reader's table of reasons: an enumerator and the warning subject
/// it is reported by.
template <class Reason>
struct ReasonToken {
  Reason reason;
  std::string_view token;
};

/// Whether `table` has the row of every reason up to `last`, each at its
/// enumerator's index: the static_assert beside a table for append_counts.
template <class Reason, std::size_t N>
[[nodiscard]] constexpr bool names_every_reason(
    const std::array<ReasonToken<Reason>, N>& table, Reason last) {
  return core::indexed_by_enumerator(table, &ReasonToken<Reason>::reason) and
         N == static_cast<std::size_t>(std::to_underlying(last)) + 1;
}

/// One warning of `code` per reason with a count (append_if_counted), in the
/// table's order: what a reader that counted by reason reports. `counts[i]` is
/// `table[i]`'s; the array types hold the two to one length.
template <class Reason, std::size_t N>
void append_counts(std::vector<Warning>& out, WarningCode code,
                   const std::array<ReasonToken<Reason>, N>& table,
                   const std::array<std::size_t, N>& counts) {
  for (const auto& [row, count] : std::views::zip(table, counts)) {
    append_if_counted(
        out, {.code = code, .subject = std::string{row.token}, .count = count});
  }
}

/// Adds a tally (a map of counts) to another: the sum, key by key.
template <class Tally>
void add_counts(Tally& to, const Tally& from) {
  for (const auto& [key, count] : from) {
    to[key] += count;
  }
}

}  // namespace mov::io::detail
