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
#include "mov/core/station_table.hpp"
#include "mov/io/error.hpp"
#include "mov/io/warning.hpp"

namespace mov::cli {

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

/// The text of a few narrow core errors, for the usage errors built from
/// them.
[[nodiscard]] std::string_view describe(core::SelectionError error) noexcept;
[[nodiscard]] std::string_view describe(core::ClassBreaksError error) noexcept;

/// `text` made safe to print: well-formed UTF-8 other than control
/// characters is kept, and every other byte is written `\xNN`. File contents
/// and names reach messages only through this.
[[nodiscard]] std::string printable(std::string_view text);

/// A path as printable text (its generic UTF-8 form).
[[nodiscard]] std::string printable_path(const std::filesystem::path& path);

namespace detail {

/// The phrase of each enumerator, for the tests that check every one is
/// distinct and non-empty.
[[nodiscard]] std::string_view phrase(io::FileOp op) noexcept;
[[nodiscard]] std::string_view phrase(io::ParseErrc code) noexcept;
[[nodiscard]] std::string_view phrase(io::NcOp op) noexcept;
[[nodiscard]] std::string_view phrase(io::WrapperFault fault) noexcept;
[[nodiscard]] std::string_view phrase(io::FormatErrc code) noexcept;
[[nodiscard]] std::string_view phrase(io::WarningCode code) noexcept;
[[nodiscard]] std::string_view phrase(UsageErrc code) noexcept;

/// The stable tokens of `code` in a Diagnostic.
[[nodiscard]] std::string_view token(io::FileOp op) noexcept;
[[nodiscard]] std::string_view token(io::ParseErrc code) noexcept;
[[nodiscard]] std::string_view token(io::NcOp op) noexcept;
[[nodiscard]] std::string_view token(io::FormatErrc code) noexcept;
[[nodiscard]] std::string_view token(UsageErrc code) noexcept;

}  // namespace detail

}  // namespace mov::cli
