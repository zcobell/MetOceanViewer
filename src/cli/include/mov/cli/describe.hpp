// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Errors and warnings as Diagnostics: fetch's sentences
// (mov/fetch/describe.hpp) with the CLI's stable tokens, the file a message
// is about, and the sentences of the CLI's own errors (core-design.md
// section 2.12: "describe() belongs to the edge"). Every function here is
// total over its type: the variants are visited and every enumerator has a
// token in a table whose order is checked at compile time.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/cli/fetched.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/series_table.hpp"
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

/// Each of the warnings, described in order.
[[nodiscard]] std::vector<Diagnostic> described(
    std::span<const io::Warning> warnings, const std::filesystem::path& file);

[[nodiscard]] Diagnostic describe(const UsageError& error);

/// Why the statistics of `file` could not be computed.
[[nodiscard]] Diagnostic describe(const core::HwmStatsError& error,
                                  const std::filesystem::path& file);

/// A series `--units system` could not convert (fetch fails, exit 1).
[[nodiscard]] Diagnostic describe(const io::UnitRefused& refused,
                                  core::UnitSystem system);

/// Why the fetched stations do not make one table (fetch fails, exit 1).
[[nodiscard]] Diagnostic describe(const io::AssembleError& error);

/// Why a station's series is not on the datum of --datum.
[[nodiscard]] Diagnostic describe(const NotOnDatum& error,
                                  std::string_view station);
/// Values of `station` before `known_from` are left out: how high its zero was
/// then is not known.
/// The warning that --datum does not apply to a series of the station.
[[nodiscard]] Diagnostic datum_not_applied(const core::gauge::SeriesKey& series,
                                           std::string_view station);
[[nodiscard]] Diagnostic height_unknown_before(core::Time known_from,
                                               std::string_view station);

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

/// Text made safe to print, and a path as such text (fetch's, the one
/// sanitizer): file contents and names reach messages only through these.
using fetch::printable;
using fetch::printable_path;

/// What work that threw reports: `out_of_memory` for std::bad_alloc,
/// `internal` for anything else (a bug). The Qt edge runs its tasks through
/// providers::run_guarded and makes both before a task starts, so the
/// out-of-memory path allocates nothing.
[[nodiscard]] Diagnostic thrown_diagnostic(fetch::Thrown thrown);

/// `fetch.<alternative>` ("fetch.no_data", "fetch.deadline_exceeded").
[[nodiscard]] std::string_view token(const fetch::Error& error) noexcept;

/// `warning.<io token>` or `fetch.<alternative>` ("fetch.fell_back").
[[nodiscard]] std::string token(const fetch::Warning& warning);

namespace detail {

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
std::size_t count<io::FormatErrc>() noexcept;
template <>
std::size_t count<UsageErrc>() noexcept;

}  // namespace detail

}  // namespace mov::cli
