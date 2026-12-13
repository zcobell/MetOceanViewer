// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// metocean-data: the arguments, the terminal and the clock, handed to run().

#include <chrono>
#include <cstddef>
#include <exception>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/cli/describe.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/run.hpp"
#include "mov/cli/terminal.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/stop_token.hpp"

namespace {

namespace cli = mov::cli;

/// A message main() prints itself, in the format the arguments ask for.
void report(cli::Severity severity, std::string_view code,
            std::string_view message, std::span<const std::string_view> args) {
  cli::terminal::write_stderr(
      cli::render(cli::Diagnostic{.severity = severity,
                                  .code = std::string{code},
                                  .message = cli::printable(message)},
                  cli::requested_diagnostics(args)));
}

}  // namespace

int main(int argc, char* argv[]) {
  std::vector<std::string_view> args;
  try {
    if (argc > 1) {
      for (const char* arg :
           std::span{argv, static_cast<std::size_t>(argc)}.subspan(1)) {
        args.emplace_back(arg);
      }
    }
    if (const auto installed = cli::terminal::install_handlers();
        not installed) {
      report(cli::Severity::warning, "interrupt_handler",
             std::format("cannot install the interrupt handler ({}); "
                         "Ctrl-C ends the program at once",
                         installed.error().message()),
             args);
    }
    const cli::Services services{
        .write_stdout = cli::terminal::write_stdout,
        .write_stderr = cli::terminal::write_stderr,
        .interrupted = mov::core::StopToken{cli::terminal::interrupt_requested},
        .now =
            [] {
              return std::chrono::floor<std::chrono::seconds>(
                  std::chrono::system_clock::now());
            },
    };
    return cli::run(args, services);
  } catch (const std::exception& e) {
    report(cli::Severity::error, "internal", e.what(), args);
  } catch (...) {
    report(cli::Severity::error, "internal", "unknown exception", args);
  }
  return cli::exit_code(cli::RunOutcome::failed);
}
