// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The command line as a Command (docs/providers-design.md section 9.3):
// parse, don't validate. Pure and Qt-free, so every rule is a table test.

#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "mov/cli/command.hpp"

namespace mov::cli {

/// What is wrong with a command line. Exit code 2, before any input is read
/// or output written; usage errors found once an input is open (an option
/// that does not apply to it, an index past its stations) use the same type.
enum class UsageErrc : std::uint8_t {
  /// No command was given.
  missing_command,
  /// Subject: the word.
  unknown_command,
  /// Subject: the option as written.
  unknown_option,
  /// An option that takes a value was the last argument. Subject: the option.
  missing_value,
  /// `--flag=value` for an option that takes none. Subject: the option.
  unexpected_value,
  /// Subject: the option.
  repeated_option,
  /// A required argument or option is absent. Subject: its name; `expected`
  /// says why it is needed.
  missing_argument,
  /// A positional argument beyond the command's. Subject: the argument.
  extra_argument,
  /// A value that does not parse. Subject: the option; `expected` says what
  /// it takes, `value` is what was given.
  bad_value,
  /// The output's extension and `--format` disagree, or neither names a
  /// format. Subject: the output path.
  format_mismatch,
  /// An option that does not apply here (to this kind of input, or with
  /// this other option). Subject: the option; `expected` says why.
  not_applicable,
  /// A v4 spelling (MetOceanData, MetOceanHWMStats). Subject: the option;
  /// `expected` is the v5 spelling.
  legacy_option,
};

struct UsageError {
  UsageErrc code;
  std::string subject{};
  /// What the option takes, or why it is needed or refused: shown after the
  /// subject.
  std::string expected{};
  /// The value given, for bad_value.
  std::string value{};
  /// Which `--help` the message points to.
  HelpTopic topic{HelpTopic::general};
  friend bool operator==(const UsageError&, const UsageError&) = default;
};

/// The arguments after the program name, as a Command.
///
///   metocean-data (--help | -h | --version)
///   metocean-data convert IN -o OUT [--format netcdf|imeds|csv|json]
///       [--stations all|I,J,...] [--crs EPSG:N] [--cold-start T]
///       [--station-file F] [--kind elevation|velocity|pressure|wind]
///       [--variable NAME] [--layer N]
///   metocean-data hwm-stats FILE --units ft|m [--through-origin]
///       [--breaks B1,...,B7] [--format text|json]
///   common: [--diagnostics text|json] [--quiet] [--help]
///
/// Options take `--name value` or `--name=value` (`-o` and `-h` are the short
/// spellings); `--` ends the options; a lone `-` is an argument (standard
/// output for `-o`). Each option may be given once. `--help` anywhere after
/// the command shows that command's help, whatever else is on the line.
/// Times are ISO 8601 UTC (core::parse_utc_datetime); v4's yyyyMMddhhmmss is
/// refused with a hint. The output format comes from `--format` or the
/// extension of `-o` (`.nc`, `.imeds`, `.csv`, `.json`); both given and
/// different is a usage error, and so is `-o -` without a text format.
[[nodiscard]] std::expected<Command, UsageError> to_command(
    std::span<const std::string_view> args);

/// The spelling of `--kind`: elevation, velocity, pressure, wind.
[[nodiscard]] std::string_view kind_token(io::AdcircKind kind) noexcept;

/// The diagnostics format the arguments ask for, for rendering a usage error
/// that to_command returned: `--diagnostics json` (or `=json`) anywhere,
/// else text.
[[nodiscard]] DiagnosticsFormat requested_diagnostics(
    std::span<const std::string_view> args) noexcept;

}  // namespace mov::cli
