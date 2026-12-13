// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// run() in-process: the arguments in; the exit code, standard output and
// standard error out, with an interrupt flag and a broken standard output
// to choose.

#pragma once

#include <chrono>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "mov/cli/run.hpp"
#include "mov/core/stop_token.hpp"

namespace mov::test {

/// What a run left behind.
struct CliResult {
  int code;
  std::string out;
  std::string err;
};

class CliHarness {
 public:
  /// The run is interrupted from the start (the flag is set).
  CliHarness& interrupted() {
    interrupt_ = [] { return true; };
    return *this;
  }

  /// The flag reads `flag()` each time it is polled: an interrupt that comes
  /// at a chosen point of the run.
  CliHarness& interrupt_when(std::function<bool()> flag) {
    interrupt_ = std::move(flag);
    return *this;
  }

  /// Standard output fails with `ec` (std::errc::broken_pipe: the reader
  /// went away).
  CliHarness& stdout_fails(std::errc ec) {
    stdout_error_ = std::make_error_code(ec);
    return *this;
  }

  [[nodiscard]] CliResult run(const std::vector<std::string>& args) const {
    CliResult result{.code = -1, .out = {}, .err = {}};
    const std::vector<std::string_view> views{args.begin(), args.end()};
    const std::optional<std::error_code> stdout_error = stdout_error_;
    const cli::Services services{
        .write_stdout = [&](std::string_view bytes)
            -> std::expected<void, std::error_code> {
          if (stdout_error) {
            return std::unexpected{*stdout_error};
          }
          result.out += bytes;
          return {};
        },
        .write_stderr = [&](std::string_view line) { result.err += line; },
        .interrupted = core::StopToken{interrupt_},
        .now = [] { return fixed_now(); },
    };
    result.code = cli::run(views, services);
    return result;
  }

  /// The creation time every station netCDF of the tests records.
  [[nodiscard]] static std::chrono::sys_seconds fixed_now() {
    return std::chrono::sys_days{std::chrono::year{2026} / 10 / 6} +
           std::chrono::hours{12};
  }

 private:
  std::function<bool()> interrupt_{[] { return false; }};
  std::optional<std::error_code> stdout_error_{};
};

/// A path as an argument.
[[nodiscard]] inline std::string arg(const std::filesystem::path& path) {
  return path.string();
}

}  // namespace mov::test
