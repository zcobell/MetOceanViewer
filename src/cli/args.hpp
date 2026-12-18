// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The argument scanner behind to_command (private to the CLI): option
// tables, the scan into options and positionals, and the value parsers the
// commands share. Each command's builder takes its CommandSpec and what was
// scanned, and returns its Action or the first UsageError.

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/cli/command.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/time.hpp"

namespace mov::cli::args {

using Usage = std::unexpected<UsageError>;

/// flag: no value. value: `--name V` or `--name=V`. optional_value: `--name`
/// alone (its value is `OptionSpec::bare`) or `--name=V`; it never takes the
/// next argument.
enum class Arity : std::uint8_t { flag, value, optional_value };

struct OptionSpec {
  std::string_view name;
  Arity arity;
  /// The value of an optional_value option given without one.
  std::string_view bare{};
};

// Every command takes these.
inline constexpr OptionSpec help_option{.name = "--help", .arity = Arity::flag};
inline constexpr OptionSpec diagnostics_option{.name = "--diagnostics",
                                               .arity = Arity::value};
inline constexpr OptionSpec quiet_option{.name = "--quiet",
                                         .arity = Arity::flag};
inline constexpr std::array common_options{help_option, diagnostics_option,
                                           quiet_option};

// Shared by several commands.
inline constexpr OptionSpec output_option{.name = "--output",
                                          .arity = Arity::value};
inline constexpr OptionSpec format_option{.name = "--format",
                                          .arity = Arity::value};
/// fetch: metric|english; hwm-stats: ft|m (the unit of its file).
inline constexpr OptionSpec units_option{.name = "--units",
                                         .arity = Arity::value};

/// A v4 spelling and what replaces it.
struct LegacySpelling {
  std::string_view name;
  std::string_view replacement;
};

/// One option as given: its long name and its value, if it takes one.
struct Given {
  std::string_view name;
  std::string_view value;
};

/// The arguments of a command, sorted into options and positionals.
struct Scanned {
  std::vector<std::string_view> positionals;
  std::vector<Given> options;

  [[nodiscard]] std::optional<std::string_view> value(
      const OptionSpec& option) const;
  [[nodiscard]] bool has(const OptionSpec& option) const;
};

struct CommandSpec;

/// Builds a command's action from its scanned arguments.
using BuildAction = std::expected<Action, UsageError> (*)(const CommandSpec&,
                                                          const Scanned&);

struct CommandSpec {
  std::string_view word;
  HelpTopic topic;
  std::span<const OptionSpec> options;
  std::span<const LegacySpelling> legacy;
  BuildAction build;
};

/// `--help` or `-h` as an option, wherever it is (not as an option's value,
/// not after `--`).
[[nodiscard]] bool asks_for_help(const CommandSpec& command,
                                 std::span<const std::string_view> args);

/// Sorts the arguments into options (each once) and positionals.
[[nodiscard]] std::expected<Scanned, UsageError> scan(
    const CommandSpec& command, std::span<const std::string_view> args);

[[nodiscard]] bool is_option(std::string_view arg);

// ---- errors -------------------------------------------------------------

[[nodiscard]] UsageError usage(UsageErrc code, const CommandSpec& command,
                               std::string_view subject,
                               std::string_view expected = {});

[[nodiscard]] UsageError bad_value(const CommandSpec& command,
                                   std::string_view option,
                                   std::string_view value,
                                   std::string_view expected);

// ---- values -------------------------------------------------------------

/// `value` as one of `names`, whose index is the enumerator.
template <class E, std::size_t N>
[[nodiscard]] std::expected<E, UsageError> one_of(
    const CommandSpec& command, std::string_view option, std::string_view value,
    const std::array<std::string_view, N>& names, std::string_view expected) {
  const auto found = std::ranges::find(names, value);
  if (found == names.end()) {
    return Usage{bad_value(command, option, value, expected)};
  }
  return static_cast<E>(found - names.begin());
}

/// A non-negative decimal integer, nothing else.
[[nodiscard]] std::optional<std::size_t> parse_index(std::string_view text);

[[nodiscard]] std::vector<std::string_view> split_commas(std::string_view text);

/// An ISO 8601 UTC time; v4's yyyyMMddhhmmss is refused with a hint.
[[nodiscard]] std::expected<core::Time, UsageError> parse_time(
    const CommandSpec& command, std::string_view option,
    std::string_view value);

/// The value of an option that names a file or a variable: not empty.
[[nodiscard]] std::expected<std::string_view, UsageError> non_empty(
    const CommandSpec& command, std::string_view option,
    std::string_view value);

[[nodiscard]] std::filesystem::path to_path(std::string_view text);

/// Parses the option's value into `field` when the option was given.
template <class T, class Parse>
[[nodiscard]] std::expected<void, UsageError> assign(std::optional<T>& field,
                                                     const Scanned& scanned,
                                                     const OptionSpec& option,
                                                     Parse parse) {
  const auto value = scanned.value(option);
  if (not value) {
    return {};
  }
  auto parsed = parse(*value);
  if (not parsed) {
    return Usage{std::move(parsed).error()};
  }
  field = T{*std::move(parsed)};
  return {};
}

[[nodiscard]] std::expected<DiagnosticsOptions, UsageError> parse_diagnostics(
    const CommandSpec& command, const Scanned& scanned);

/// `-o OUT|-` with `--format`: the format from the option or the
/// extension, which must agree; standard output takes text formats only.
/// Absent `-o` is missing_argument.
[[nodiscard]] std::expected<Output, UsageError> parse_output(
    const CommandSpec& command, const Scanned& scanned);

/// The one positional argument of a command: an input file.
[[nodiscard]] std::expected<std::filesystem::path, UsageError>
single_positional(const CommandSpec& command, const Scanned& scanned,
                  std::string_view name, std::string_view what);

}  // namespace mov::cli::args
