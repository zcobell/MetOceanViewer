// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The offline commands run() dispatches to, one execute() each, and the
// texts of --help and --version (private to the CLI).

#pragma once

#include <string>

#include "mov/cli/command.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/run.hpp"

namespace mov::cli {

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
