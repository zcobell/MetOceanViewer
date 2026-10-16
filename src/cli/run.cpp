// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/run.hpp"

#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "execution.hpp"
#include "mov/cli/command.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/terminal.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/overloaded.hpp"

namespace mov::cli {

namespace {

constexpr std::string_view program = "metocean-data";

std::string_view severity_word(Severity severity) noexcept {
  switch (severity) {
    case Severity::error:
      return "error";
    case Severity::warning:
      return "warning";
  }
  std::unreachable();  // the switch is total
}

/// `text` as a JSON string. The text is printable() already (valid UTF-8, no
/// control characters), so only `"` and `\` need escaping.
std::string json_string(std::string_view text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' or c == '\\') {
      out += '\\';
    }
    out += c;
  }
  out += '"';
  return out;
}

Execution dispatch(const Command& command, const Context& context) {
  return std::visit(
      core::Overloaded{
          [](const ShowHelp& help) {
            return Execution{.outcome = RunOutcome::ok,
                             .standard_output = help_text(help.topic)};
          },
          [](ShowVersion) {
            return Execution{.outcome = RunOutcome::ok,
                             .standard_output = version_text()};
          },
          [&](const ConvertCommand& c) { return execute(c, context); },
          [&](const HwmStatsCommand& c) { return execute(c, context); }},
      command.action);
}

/// Writes the output of a run that commits; a reader that went away is not
/// a failure (the run keeps its outcome), any other write error is.
RunOutcome commit_standard_output(const Execution& execution,
                                  const Context& context) {
  if (execution.standard_output.empty()) {
    return execution.outcome;
  }
  const auto written = context.services.write_stdout(execution.standard_output);
  if (written or terminal::is_broken_pipe(written.error())) {
    return execution.outcome;
  }
  context.reporter.report(
      Diagnostic{.severity = Severity::error,
                 .code = "file.write",
                 .message = std::format("cannot write standard output: {}",
                                        printable(written.error().message()))});
  return join(execution.outcome, RunOutcome::failed);
}

}  // namespace

std::string render(const Diagnostic& diagnostic, DiagnosticsFormat format) {
  switch (format) {
    case DiagnosticsFormat::text:
      return std::format("{}: {}: {}\n", program,
                         severity_word(diagnostic.severity),
                         diagnostic.message);
    case DiagnosticsFormat::json:
      return std::format(
          "{{\"severity\":{},\"code\":{},\"message\":{},\"subject\":{},"
          "\"count\":{}}}\n",
          json_string(severity_word(diagnostic.severity)),
          json_string(diagnostic.code), json_string(diagnostic.message),
          json_string(diagnostic.subject), diagnostic.count);
  }
  std::unreachable();  // the switch is total
}

void Reporter::report(const Diagnostic& diagnostic) const {
  if (diagnostic.severity == Severity::warning and
      options_.verbosity == Verbosity::quiet) {
    return;
  }
  write_stderr_(render(diagnostic, options_.format));
}

int run(std::span<const std::string_view> args, const Services& services) {
  const auto command = to_command(args);
  if (not command) {
    const Reporter reporter{
        DiagnosticsOptions{.format = requested_diagnostics(args)},
        services.write_stderr};
    reporter.report(describe(command.error()));
    return exit_code(RunOutcome::usage);
  }
  const Reporter reporter{command->diagnostics, services.write_stderr};
  const Context context{.services = services, .reporter = reporter};
  Execution execution = dispatch(*command, context);
  // The flag decides, not what the work returned: work that finished just
  // as the interrupt came still ends the run as interrupted, uncommitted.
  if (services.interrupted.stop_requested()) {
    execution.outcome = join(execution.outcome, RunOutcome::interrupted);
  }
  const RunOutcome outcome = commits_output(execution.outcome)
                                 ? commit_standard_output(execution, context)
                                 : execution.outcome;
  return exit_code(outcome);
}

}  // namespace mov::cli
