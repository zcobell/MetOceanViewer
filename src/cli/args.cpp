// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "args.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "mov/cli/command.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"

namespace mov::cli::args {

namespace {

/// The long name of a short option, or the argument itself.
std::string_view long_name(std::string_view arg) {
  if (arg == "-o") {
    return output_option.name;
  }
  if (arg == "-h") {
    return help_option.name;
  }
  return arg;
}

/// `--name=value` split at the `=` (only long options take one).
struct OptionText {
  std::string_view written;  // as given, without `=value`
  std::optional<std::string_view> value;
};

OptionText split_option(std::string_view arg) {
  const std::size_t equals =
      arg.starts_with("--") ? arg.find('=') : std::string_view::npos;
  if (equals == std::string_view::npos) {
    return OptionText{.written = arg, .value = std::nullopt};
  }
  return OptionText{.written = arg.substr(0, equals),
                    .value = arg.substr(equals + 1)};
}

std::optional<OptionSpec> find_option(const CommandSpec& command,
                                      std::string_view name) {
  for (const auto table :
       {std::span<const OptionSpec>{common_options}, command.options}) {
    const auto it = std::ranges::find(table, name, &OptionSpec::name);
    if (it != table.end()) {
      return *it;
    }
  }
  return std::nullopt;
}

UsageError unknown(const CommandSpec& command, std::string_view name) {
  const auto legacy =
      std::ranges::find(command.legacy, name, &LegacySpelling::name);
  if (legacy != command.legacy.end()) {
    return usage(UsageErrc::legacy_option, command, name, legacy->replacement);
  }
  return usage(UsageErrc::unknown_option, command, name);
}

/// The option at `args[i]`, with its value; advances `i` past what it used.
std::expected<Given, UsageError> scan_option(
    const CommandSpec& command, std::span<const std::string_view> args,
    std::size_t& i) {
  const OptionText text = split_option(args[i]);
  const std::string_view name = long_name(text.written);
  const auto spec = find_option(command, name);
  if (not spec) {
    return Usage{unknown(command, text.written)};
  }
  if (spec->arity == Arity::flag) {
    if (text.value) {
      return Usage{usage(UsageErrc::unexpected_value, command, name)};
    }
    return Given{.name = spec->name, .value = {}};
  }
  if (text.value) {
    return Given{.name = spec->name, .value = *text.value};
  }
  if (spec->arity == Arity::optional_value) {
    // Never the next argument: `--progress -o x` and `--progress always` must
    // not read the following word as the value.
    return Given{.name = spec->name, .value = spec->bare};
  }
  if (i + 1 >= args.size()) {
    return Usage{usage(UsageErrc::missing_value, command, name)};
  }
  ++i;
  return Given{.name = spec->name, .value = args[i]};
}

constexpr std::array<std::string_view, 4> output_format_names{"netcdf", "imeds",
                                                              "csv", "json"};
static_assert(static_cast<std::size_t>(OutputFormat::json) + 1 ==
              output_format_names.size());

std::optional<OutputFormat> format_of_extension(
    const std::filesystem::path& path) {
  constexpr std::array<std::string_view, 4> extensions{".nc", ".imeds", ".csv",
                                                       ".json"};
  static_assert(extensions.size() == output_format_names.size());
  std::string extension = path.extension().string();
  std::ranges::transform(extension, extension.begin(), core::ascii::to_lower);
  const auto it = std::ranges::find(extensions, extension);
  if (it == extensions.end()) {
    return std::nullopt;
  }
  return static_cast<OutputFormat>(it - extensions.begin());
}

std::expected<Output, UsageError> stdout_output(
    const CommandSpec& command, std::optional<OutputFormat> format) {
  if (not format) {
    return Usage{usage(UsageErrc::format_mismatch, command, "-",
                       "standard output needs --format imeds, csv or json")};
  }
  const auto text = text_format(*format);
  if (not text) {
    return Usage{usage(UsageErrc::format_mismatch, command, "-",
                       "station netCDF is binary and cannot go to standard "
                       "output; write it to a file")};
  }
  return Output{StdoutOutput{.format = *text}};
}

std::expected<Output, UsageError> file_output(
    const CommandSpec& command, std::string_view target,
    std::optional<OutputFormat> format) {
  std::filesystem::path path = to_path(target);
  const std::optional<OutputFormat> by_extension = format_of_extension(path);
  if (format and by_extension and *format != *by_extension) {
    return Usage{
        usage(UsageErrc::format_mismatch, command, target,
              std::format(
                  "the extension says {} and --format says {}",
                  output_format_names[static_cast<std::size_t>(*by_extension)],
                  output_format_names[static_cast<std::size_t>(*format)]))};
  }
  const std::optional<OutputFormat> chosen = format ? format : by_extension;
  if (not chosen) {
    return Usage{usage(UsageErrc::format_mismatch, command, target,
                       "the extension names no format (.nc, .imeds, .csv, "
                       ".json); give --format netcdf, imeds, csv or json")};
  }
  return Output{FileOutput{.path = std::move(path), .format = *chosen}};
}

}  // namespace

std::optional<std::string_view> Scanned::value(const OptionSpec& option) const {
  const auto it = std::ranges::find(options, option.name, &Given::name);
  return it == options.end() ? std::nullopt
                             : std::optional<std::string_view>{it->value};
}

bool Scanned::has(const OptionSpec& option) const {
  return std::ranges::find(options, option.name, &Given::name) != options.end();
}

bool is_option(std::string_view arg) {
  return arg.size() > 1 and arg.front() == '-';
}

std::expected<Scanned, UsageError> scan(
    const CommandSpec& command, std::span<const std::string_view> args) {
  Scanned out;
  bool options_ended = false;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string_view arg = args[i];
    if (options_ended or not is_option(arg)) {
      out.positionals.push_back(arg);
      continue;
    }
    if (arg == "--") {
      options_ended = true;
      continue;
    }
    auto given = scan_option(command, args, i);
    if (not given) {
      return Usage{std::move(given).error()};
    }
    if (out.has(OptionSpec{.name = given->name, .arity = Arity::flag})) {
      return Usage{usage(UsageErrc::repeated_option, command, given->name)};
    }
    out.options.push_back(*given);
  }
  return out;
}

bool asks_for_help(const CommandSpec& command,
                   std::span<const std::string_view> args) {
  for (std::size_t i = 0; i < args.size() and args[i] != "--"; ++i) {
    if (not is_option(args[i])) {
      continue;
    }
    const OptionText text = split_option(args[i]);
    const auto spec = find_option(command, long_name(text.written));
    if (spec and spec->name == help_option.name) {
      return true;
    }
    if (spec and spec->arity == Arity::value and not text.value) {
      ++i;  // its value, whatever it looks like
    }
  }
  return false;
}

UsageError usage(UsageErrc code, const CommandSpec& command,
                 std::string_view subject, std::string_view expected) {
  return UsageError{.code = code,
                    .subject = std::string{subject},
                    .expected = std::string{expected},
                    .topic = command.topic};
}

UsageError bad_value(const CommandSpec& command, std::string_view option,
                     std::string_view value, std::string_view expected) {
  return UsageError{.code = UsageErrc::bad_value,
                    .subject = std::string{option},
                    .expected = std::string{expected},
                    .value = std::string{value},
                    .topic = command.topic};
}

std::optional<std::size_t> parse_index(std::string_view text) {
  std::size_t value{};
  const auto [end, ec] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{} or end != text.data() + text.size() or text.empty()) {
    return std::nullopt;
  }
  return value;
}

std::vector<std::string_view> split_commas(std::string_view text) {
  return core::to_vector(std::views::split(text, ',') |
                         std::views::transform([](auto part) {
                           return std::string_view(part.begin(), part.end());
                         }));
}

std::expected<core::Time, UsageError> parse_time(const CommandSpec& command,
                                                 std::string_view option,
                                                 std::string_view value) {
  const auto time = core::parse_utc_datetime(value);
  if (time) {
    return *time;
  }
  // v4's yyyyMMddhhmmss, which it read as local time.
  const bool v4_form =
      value.size() == 14 and std::ranges::all_of(value, core::ascii::is_digit);
  return Usage{bad_value(
      command, option, value,
      v4_form ? "an ISO 8601 UTC time such as 2026-09-01T00:00:00Z (v4's "
                "yyyyMMddhhmmss, which v4 read as local time, is not "
                "accepted)"
              : "an ISO 8601 UTC time such as 2026-09-01T00:00:00Z")};
}

std::expected<std::string_view, UsageError> non_empty(
    const CommandSpec& command, std::string_view option,
    std::string_view value) {
  if (value.empty()) {
    return Usage{bad_value(command, option, value, "a non-empty value")};
  }
  return value;
}

std::filesystem::path to_path(std::string_view text) {
  return std::filesystem::path{std::string{text}};
}

std::expected<DiagnosticsOptions, UsageError> parse_diagnostics(
    const CommandSpec& command, const Scanned& scanned) {
  constexpr std::array<std::string_view, 2> names{"text", "json"};
  const auto format = one_of<DiagnosticsFormat>(
      command, diagnostics_option.name,
      scanned.value(diagnostics_option).value_or("text"), names,
      "text or json");
  if (not format) {
    return Usage{format.error()};
  }
  return DiagnosticsOptions{.format = *format,
                            .verbosity = scanned.has(quiet_option)
                                             ? Verbosity::quiet
                                             : Verbosity::normal};
}

std::expected<Output, UsageError> parse_output(const CommandSpec& command,
                                               const Scanned& scanned) {
  const auto target = scanned.value(output_option);
  if (not target) {
    return Usage{usage(UsageErrc::missing_argument, command, "-o/--output",
                       "where to write: a file, or - for standard output")};
  }
  if (target->empty()) {
    return Usage{
        bad_value(command, output_option.name, "", "a file name, or -")};
  }
  std::optional<OutputFormat> format;
  const auto parsed = assign(format, scanned, format_option, [&](auto v) {
    return one_of<OutputFormat>(command, format_option.name, v,
                                output_format_names,
                                "netcdf, imeds, csv or json");
  });
  if (not parsed) {
    return Usage{parsed.error()};
  }
  return *target == "-" ? stdout_output(command, format)
                        : file_output(command, *target, format);
}

std::expected<std::filesystem::path, UsageError> single_positional(
    const CommandSpec& command, const Scanned& scanned, std::string_view name,
    std::string_view what) {
  if (scanned.positionals.empty()) {
    return Usage{usage(UsageErrc::missing_argument, command, name, what)};
  }
  if (scanned.positionals.size() > 1) {
    return Usage{
        usage(UsageErrc::extra_argument, command, scanned.positionals[1])};
  }
  const std::string_view given = scanned.positionals.front();
  if (given.empty()) {
    return Usage{bad_value(command, name, given, "a file name")};
  }
  if (given == "-") {
    return Usage{bad_value(command, name, given,
                           "a file name (standard input is not supported)")};
  }
  return to_path(given);
}

}  // namespace mov::cli::args
