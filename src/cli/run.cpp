// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/run.hpp"

#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "commands.hpp"
#include "mov/cli/command.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/terminal.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/overloaded.hpp"

namespace mov::cli {

namespace {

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

CommandResult dispatch(const Command& command, const Context& context) {
  return std::visit(
      core::Overloaded{
          [](const ShowHelp& help) {
            return CommandResult{.outcome = RunOutcome::ok,
                                 .standard_output = help_text(help.topic)};
          },
          [](ShowVersion) {
            return CommandResult{.outcome = RunOutcome::ok,
                                 .standard_output = version_text()};
          },
          [&](const ConvertCommand& c) { return execute(c, context); },
          [&](const HwmStatsCommand& c) { return execute(c, context); },
          // start() hands these to Services::start_network.
          [](const FetchCommand&) -> CommandResult { std::unreachable(); },
          [](const StationsCommand&) -> CommandResult { std::unreachable(); }},
      command.action);
}

/// Whether the command uses the network.
bool is_network(const Action& action) noexcept {
  return std::holds_alternative<FetchCommand>(action) or
         std::holds_alternative<StationsCommand>(action);
}

/// The network command as a NetworkAction (is_network(action)).
NetworkAction network_action(const Action& action) {
  if (const auto* f = std::get_if<FetchCommand>(&action)) {
    return NetworkAction{std::in_place_type<FetchCommand>, *f};
  }
  return NetworkAction{std::in_place_type<StationsCommand>,
                       std::get<StationsCommand>(action)};
}

/// The word of a network command, for needs_network.
std::string_view word_of(const Action& action) {
  return std::holds_alternative<FetchCommand>(action) ? "fetch" : "stations";
}

/// `fetch --progress`: always, or auto on a terminal.
ProgressLines resolve_progress(const Action& action, const Services& services) {
  const auto* fetch = std::get_if<FetchCommand>(&action);
  if (fetch == nullptr) {
    return ProgressLines::hidden;
  }
  const auto shown = [](bool on) {
    return on ? ProgressLines::shown : ProgressLines::hidden;
  };
  switch (fetch->progress) {
    case ProgressMode::never:
      return ProgressLines::hidden;
    case ProgressMode::automatic:
      return shown(services.stderr_is_terminal and
                   services.stderr_is_terminal());
    case ProgressMode::always:
      return ProgressLines::shown;
  }
  std::unreachable();  // the switch is total
}

/// What a run keeps until its command finishes: the reporter, and the
/// services the command uses.
struct RunState {
  const Services& services;
  Reporter reporter;
};

/// Writes the output of a run that commits; a reader that went away is not
/// a failure (the run keeps its outcome), any other write error is.
RunOutcome commit_standard_output(const CommandResult& result,
                                  const Context& context) {
  if (result.standard_output.empty()) {
    return result.outcome;
  }
  const auto written = context.services.write_stdout(result.standard_output);
  if (written or terminal::is_broken_pipe(written.error())) {
    return result.outcome;
  }
  context.reporter.report(
      Diagnostic{.severity = Severity::error,
                 .code = "file.write",
                 .message = std::format("cannot write standard output: {}",
                                        printable(written.error().message()))});
  return join(result.outcome, RunOutcome::failed);
}

}  // namespace

std::string render(const Diagnostic& diagnostic, DiagnosticsFormat format) {
  switch (format) {
    case DiagnosticsFormat::text:
      return std::format("{}: {}: {}\n", program_name,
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

namespace {

int finalize(CommandResult result, const Context& context) {
  // Until a file is committed the flag decides, not what the work returned:
  // work that finished just as the interrupt came still ends the run as
  // interrupted, with nothing written. Once a file is committed the run has
  // succeeded, and 130 would claim a target untouched that is not.
  if (not result.committed and context.services.interrupted.stop_requested()) {
    result.outcome = join(result.outcome, RunOutcome::interrupted);
  }
  const RunOutcome outcome = commits_output(result.outcome)
                                 ? commit_standard_output(result, context)
                                 : result.outcome;
  return exit_code(outcome);
}

}  // namespace

void start(std::span<const std::string_view> args, const Services& services,
           std::function<void(int)> on_exit) {
  const auto command = to_command(args);
  if (not command) {
    const Reporter reporter{
        DiagnosticsOptions{.format = requested_diagnostics(args)},
        services.write_stderr};
    reporter.report(describe(command.error()));
    on_exit(exit_code(RunOutcome::usage));
    return;
  }
  auto state = std::make_shared<RunState>(RunState{
      .services = services,
      .reporter = Reporter{command->diagnostics, services.write_stderr,
                           resolve_progress(command->action, services)}});
  if (not is_network(command->action)) {
    const Context context{.services = services, .reporter = state->reporter};
    on_exit(finalize(dispatch(*command, context), context));
    return;
  }
  if (not services.start_network) {
    state->reporter.report(
        describe(UsageError{.code = UsageErrc::needs_network,
                            .subject = std::string{word_of(command->action)}}));
    on_exit(exit_code(RunOutcome::usage));
    return;
  }
  services.start_network(
      network_action(command->action), state->reporter,
      [state, on_exit = std::move(on_exit)](CommandResult result) {
        const Context context{.services = state->services,
                              .reporter = state->reporter};
        on_exit(finalize(std::move(result), context));
      });
}

int run(std::span<const std::string_view> args, const Services& services) {
  Services offline = services;
  offline.start_network = {};
  std::optional<int> code;
  start(args, offline, [&code](int c) { code = c; });
  return code.value_or(exit_code(RunOutcome::failed));
}

}  // namespace mov::cli
