// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What run() dispatches to: one function per command (private to the CLI).

#pragma once

#include <string>

#include "mov/cli/command.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/run.hpp"

namespace mov::cli {

/// What a command reports back to run(): how it ended, and what it has for
/// standard output, which run() writes only when the outcome commits
/// (outcome.hpp). Files are written by the command itself, atomically, and
/// only on success.
struct Execution {
  RunOutcome outcome;
  std::string standard_output{};
};

/// What a command may use: the process's services and where its
/// diagnostics go.
struct Context {
  const Services& services;
  const Reporter& reporter;
};

[[nodiscard]] Execution execute(const ConvertCommand& command,
                                const Context& context);

[[nodiscard]] Execution execute(const HwmStatsCommand& command,
                                const Context& context);

/// The text `--help` prints for a topic, ending in a newline.
[[nodiscard]] std::string help_text(HelpTopic topic);

/// `metocean-data <version>`, ending in a newline.
[[nodiscard]] std::string version_text();

}  // namespace mov::cli
