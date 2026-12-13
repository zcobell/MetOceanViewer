// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What run() dispatches to: one function per command (private to the CLI).

#pragma once

#include <string>

#include "mov/cli/command.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/run.hpp"

namespace mov::cli {

/// What a command reports back to run(): how it ended, what it has for
/// standard output (which run() writes only when the outcome commits,
/// outcome.hpp), and whether it committed a file. Files are written by the
/// command itself, atomically, and only on success.
///
/// The commit is the decision point: once the file is in place the run has
/// succeeded, and an interrupt that comes later does not turn it into 130
/// (which promises an untouched target).
struct CommandResult {
  RunOutcome outcome;
  std::string standard_output{};
  bool committed{false};
};

/// What a command may use: the process's services and where its
/// diagnostics go.
struct Context {
  const Services& services;
  const Reporter& reporter;
};

[[nodiscard]] CommandResult execute(const ConvertCommand& command,
                                    const Context& context);

[[nodiscard]] CommandResult execute(const HwmStatsCommand& command,
                                    const Context& context);

/// The text `--help` prints for a topic, ending in a newline.
[[nodiscard]] std::string help_text(HelpTopic topic);

/// `metocean-data <version>`, ending in a newline.
[[nodiscard]] std::string version_text();

}  // namespace mov::cli
