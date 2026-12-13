// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `metocean-data` as a function (docs/providers-design.md section 9.3): the
// arguments and the services of the process in, the exit code out. main()
// passes the real terminal and clock; the tests pass strings and a fixed
// time, and call it in-process.

#pragma once

#include <chrono>
#include <expected>
#include <functional>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

#include "mov/cli/command.hpp"
#include "mov/cli/describe.hpp"
#include "mov/core/stop_token.hpp"

namespace mov::cli {

/// What a run may touch besides the files its command names.
struct Services {
  /// Writes bytes to standard output, all or an error (EPIPE when the reader
  /// went away). Called at most once per run, with the whole output, and
  /// only when the run succeeded.
  std::function<std::expected<void, std::error_code>(std::string_view)>
      write_stdout;
  /// Writes one diagnostic line (with its newline) to standard error. Its
  /// failures are ignored: there is nowhere left to report them.
  std::function<void(std::string_view)> write_stderr;
  /// True once the user asked the run to stop (SIGINT, Ctrl-C). Polled by the
  /// readers between records and checked before any output is committed.
  core::StopToken interrupted;
  /// The time a station netCDF file records as its creation.
  std::function<std::chrono::sys_seconds()> now;
};

/// Prints diagnostics in the format and verbosity asked for.
class Reporter {
 public:
  Reporter(DiagnosticsOptions options,
           std::function<void(std::string_view)> write_stderr)
      : options_{options}, write_stderr_{std::move(write_stderr)} {}

  /// Errors always; warnings unless quiet.
  void report(const Diagnostic& diagnostic) const;

 private:
  DiagnosticsOptions options_;
  std::function<void(std::string_view)> write_stderr_;
};

/// One diagnostic as the line `report` writes, newline included:
/// `metocean-data: warning: <message>`, or a JSON object
/// `{"severity":…,"code":…,"message":…,"subject":…,"count":…}`.
[[nodiscard]] std::string render(const Diagnostic& diagnostic,
                                 DiagnosticsFormat format);

/// Runs the command line `args` (without the program name) and returns the
/// exit code (outcome.hpp). Output is committed only on success; the run
/// ends as interrupted (130) whenever `services.interrupted` is set when it
/// finishes, whatever its commands returned; a broken standard output ends
/// it quietly with the code it would have had.
[[nodiscard]] int run(std::span<const std::string_view> args,
                      const Services& services);

}  // namespace mov::cli
