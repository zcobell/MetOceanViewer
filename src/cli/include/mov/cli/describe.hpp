// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Errors and warnings as text: the one place where the values of core, io
// and the CLI become sentences (core-design.md section 2.12: "describe()
// belongs to the edge"). Every function here is total over its type: the
// variants are visited and every enumerator has a row in a table whose
// order is checked at compile time.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "mov/cli/to_command.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/warning.hpp"

namespace mov::cli {

/// The name every message starts with.
inline constexpr std::string_view program_name = "metocean-data";

enum class Severity : std::uint8_t { error, warning };

/// One message for standard error. `code` is a stable token for scripts
/// (`parse.bad_number`, `warning.times_reordered`, `usage.unknown_option`);
/// `message` is the sentence, already escaped for a terminal (valid UTF-8,
/// no control characters). `subject` and `count` repeat what the message
/// says, for the JSON form.
struct Diagnostic {
  Severity severity;
  std::string code;
  std::string message;
  std::string subject{};
  std::size_t count{1};
  friend bool operator==(const Diagnostic&, const Diagnostic&) = default;
};

/// An io error while reading or writing `file` (empty: none to name). Errors
/// that carry their own path (FileError, NcError) name that one.
[[nodiscard]] Diagnostic describe(const io::Error& error,
                                  const std::filesystem::path& file);

/// A warning a reader or writer of `file` returned.
[[nodiscard]] Diagnostic describe(const io::Warning& warning,
                                  const std::filesystem::path& file);

[[nodiscard]] Diagnostic describe(const UsageError& error);

/// Why the statistics of `file` could not be computed.
[[nodiscard]] Diagnostic describe(const core::HwmStatsError& error,
                                  const std::filesystem::path& file);

struct UnitRefused;  // series_output.hpp

/// A series `--units system` could not convert (fetch fails, exit 1).
[[nodiscard]] Diagnostic describe(const UnitRefused& refused,
                                  core::UnitSystem system);

/// The text of a few narrow core errors, for the usage errors built from
/// them.
[[nodiscard]] std::string_view describe(core::SelectionError error) noexcept;
[[nodiscard]] std::string_view describe(core::ClassBreaksError error) noexcept;

/// Why a station's catalog entry does not offer a request (core::offered).
[[nodiscard]] std::string_view describe(core::coops::NotOffered why) noexcept;
[[nodiscard]] std::string_view describe(core::usgs::NotOffered why) noexcept;

/// "the file has N stations, 0 to N-1" (and the singular, and "the file has
/// no stations"):
/// what a station index must be below.
[[nodiscard]] std::string describe_station_count(std::size_t count);

/// `text` made safe to print: well-formed UTF-8 is kept, except what a
/// terminal acts on (C0 and C1 controls, DEL, the bidirectional overrides
/// and isolates U+202A-U+202E and U+2066-U+2069), whose bytes are written
/// `\xNN`, as is every byte that is not UTF-8. File contents and names reach
/// messages only through this.
[[nodiscard]] std::string printable(std::string_view text);

/// A path as printable text (its generic UTF-8 form).
[[nodiscard]] std::string printable_path(const std::filesystem::path& path);

/// `fetch.<alternative>` ("fetch.no_data", "fetch.deadline_exceeded").
[[nodiscard]] std::string_view token(const fetch::Error& error) noexcept;

namespace detail {

/// The phrase of each enumerator, for the tests that check every one is
/// distinct and non-empty.
[[nodiscard]] std::string_view phrase(io::FileOp op) noexcept;
[[nodiscard]] std::string_view phrase(io::ParseErrc code) noexcept;
[[nodiscard]] std::string_view phrase(io::NcOp op) noexcept;
[[nodiscard]] std::string_view phrase(io::WrapperFault fault) noexcept;
[[nodiscard]] std::string_view phrase(io::FormatErrc code) noexcept;
[[nodiscard]] std::string_view phrase(io::WarningCode code) noexcept;

/// The stable tokens of `code` in a Diagnostic.
[[nodiscard]] std::string_view token(io::FileOp op) noexcept;
[[nodiscard]] std::string_view token(io::ParseErrc code) noexcept;
[[nodiscard]] std::string_view token(io::NcOp op) noexcept;
[[nodiscard]] std::string_view token(io::FormatErrc code) noexcept;
[[nodiscard]] std::string_view token(UsageErrc code) noexcept;

/// The number of rows of E's table: one per enumerator, so a test can walk
/// every enumerator.
template <class E>
[[nodiscard]] std::size_t count() noexcept;
template <>
std::size_t count<io::FileOp>() noexcept;
template <>
std::size_t count<io::ParseErrc>() noexcept;
template <>
std::size_t count<io::NcOp>() noexcept;
template <>
std::size_t count<io::WrapperFault>() noexcept;
template <>
std::size_t count<io::FormatErrc>() noexcept;
template <>
std::size_t count<io::WarningCode>() noexcept;
template <>
std::size_t count<UsageErrc>() noexcept;

}  // namespace detail

}  // namespace mov::cli
