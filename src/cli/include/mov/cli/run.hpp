// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `metocean-data` as a function (docs/providers-design.md section 9.3): the
// arguments and the services of the process in, the exit code out. main()
// passes the real terminal and clock; the tests pass strings and a fixed
// time, and call it in-process.

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "mov/cli/command.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/core/stop_token.hpp"

namespace mov::cli {

/// What a command reports back: how it ended, what it has for standard
/// output (written only when the outcome commits, outcome.hpp), and whether
/// it committed a file. Files are written by the command itself,
/// atomically, and only on success.
///
/// The commit is the decision point: once the file is in place the run has
/// succeeded, and an interrupt that comes later does not turn it into 130
/// (which promises an untouched target).
struct CommandResult {
  RunOutcome outcome;
  std::string standard_output{};
  bool committed{false};
};

/// Whether a Reporter writes the progress lines of `fetch --progress`
/// (start() decides, from the option and the terminal).
enum class ProgressLines : std::uint8_t { hidden, shown };

/// Prints diagnostics in the format and verbosity asked for, and, when
/// `ProgressLines::shown`, the progress lines.
class Reporter {
 public:
  Reporter(DiagnosticsOptions options,
           std::function<void(std::string_view)> write_stderr,
           ProgressLines progress_lines = ProgressLines::hidden)
      : options_{options},
        write_stderr_{std::move(write_stderr)},
        progress_lines_{progress_lines} {}

  /// Errors always; warnings unless quiet.
  void report(const Diagnostic& diagnostic) const;

  /// One progress line, newline included, to standard error; nothing when
  /// hidden. Not a diagnostic: --quiet and --diagnostics do not change it.
  void progress(std::string_view line) const {
    if (progress_lines_ == ProgressLines::shown) {
      write_stderr_(line);
    }
  }

 private:
  DiagnosticsOptions options_;
  std::function<void(std::string_view)> write_stderr_;
  ProgressLines progress_lines_;
};

/// Starts a network command; calls `done` exactly once, with the result.
/// The Reporter stays valid until `done` is called, and not after.
using StartNetwork =
    std::function<void(const NetworkAction& action, const Reporter& reporter,
                       std::function<void(CommandResult)> done)>;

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
  /// Runs `fetch` and `stations` (the Qt build's runner, on its event
  /// loop). Empty in a build without the Qt layers, where those commands
  /// are a usage error (needs_network).
  StartNetwork start_network{};
  /// Whether standard error is a terminal (`fetch --progress=auto`). Empty:
  /// no.
  std::function<bool()> stderr_is_terminal{};
};

/// One diagnostic as the line `report` writes, newline included:
/// `metocean-data: warning: <message>`, or a JSON object
/// `{"severity":…,"code":…,"message":…,"subject":…,"count":…}`.
[[nodiscard]] std::string render(const Diagnostic& diagnostic,
                                 DiagnosticsFormat format);

/// Runs the command line `args` (without the program name) and calls
/// `on_exit` once with the exit code (outcome.hpp): before returning for
/// the commands that work on local files, later (from the event loop) for
/// the network commands. Output is committed only on success; until a file
/// is committed, the run ends as interrupted (130) whenever
/// `services.interrupted` is set when it finishes, whatever its commands
/// returned; a broken standard output ends it quietly with the code it
/// would have had. `services` must outlive the call to `on_exit`.
void start(std::span<const std::string_view> args, const Services& services,
           std::function<void(int)> on_exit);

/// start() without the network, for a program without an event loop: the
/// exit code. `services.start_network` is not used, so `fetch` and
/// `stations` are a usage error (needs_network).
[[nodiscard]] int run(std::span<const std::string_view> args,
                      const Services& services);

}  // namespace mov::cli
