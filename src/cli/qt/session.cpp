// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A network command's run: how it ends (session.hpp).

#include "session.hpp"

#include <QMetaObject>
#include <QObject>
#include <expected>
#include <functional>
#include <tuple>
#include <utility>
#include <variant>

#include "mov/cli/describe.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/qt/recording_transport.hpp"
#include "mov/cli/run.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/io/error.hpp"
#include "mov/providers/take_finished.hpp"

namespace mov::cli::qt::detail {

namespace {

/// Why a recording was not saved, or nothing for a save the flag stopped.
std::optional<Diagnostic> save_problem(
    const SaveError& error, const std::filesystem::path& cassette_dir) {
  return std::visit(
      core::Overloaded{
          [&](SaveErrc code) -> std::optional<Diagnostic> {
            return Diagnostic{
                .severity = Severity::error,
                .code = "cassette",
                .message = code == SaveErrc::names_key
                               ? "the recording names an API key: not saved"
                               : "the cassette directory's name is not "
                                 "[a-z0-9_]+: not saved",
                .subject = printable_path(cassette_dir)};
          },
          [&](const io::Error& e) -> std::optional<Diagnostic> {
            if (std::holds_alternative<io::Cancelled>(e)) {
              return std::nullopt;
            }
            return describe(e, cassette_dir);
          }},
      error);
}

}  // namespace

Session::Session(RunContext context, std::function<void(CommandResult)> done)
    : ctx_{std::move(context)}, done_{std::move(done)} {}

Session::~Session() = default;

void Session::interrupt() {
  switch (phase_) {
    case Phase::running:
      cancel_pending();
      finish(CommandResult{.outcome = RunOutcome::interrupted});
      return;
    case Phase::writing:
      // The write polls the flag and ends the run (end_with).
      cancel_pending();
      return;
    case Phase::done:
      return;
  }
}

void Session::end_with(Ending ending) {
  for (const Diagnostic& d : ending.diagnostics) {
    report(d);
  }
  if (not ending.result.committed and interrupted()) {
    ending.result.outcome = RunOutcome::interrupted;
  }
  finish(std::move(ending.result));
}

void Session::finish(CommandResult result) {
  if (phase_ == Phase::done) {
    return;
  }
  phase_ = Phase::done;
  // Exchanges already queued still complete after this: closed keeps them
  // out, and the writer gets its own copy (the bodies are shared, not
  // copied), so nothing the main thread does touches what it reads.
  const bool save =
      ctx_.recording and result.outcome != RunOutcome::interrupted and
      result.outcome != RunOutcome::usage and not interrupted() and
      (not ctx_.recording->exchanges.empty() or ctx_.recording->refused_key);
  if (ctx_.recording) {
    ctx_.recording->closed = true;
  }
  if (not save) {
    deliver(std::move(result));
    return;
  }
  using Saved = std::expected<void, SaveError>;
  std::ignore =
      write_guarded(
          *ctx_.writer,
          [dir = *ctx_.cassette_dir, recording = *ctx_.recording,
           stop =
               ctx_.config->interrupted]() -> std::expected<void, Diagnostic> {
            const Saved saved = save_cassette(dir, recording, stop);
            if (saved) {
              return {};
            }
            if (auto problem = save_problem(saved.error(), dir)) {
              return std::unexpected{*std::move(problem)};
            }
            return {};  // stopped by the flag: the run decides (run.cpp)
          },
          [](Diagnostic d) -> std::expected<void, Diagnostic> {
            return std::unexpected{std::move(d)};
          })
          .then(this, [this, result = std::move(result)](
                          QFuture<std::expected<void, Diagnostic>> f) mutable {
            auto saved = providers::take_finished(f);
            if (not saved) {
              report(saved.error());
              result.outcome = join(result.outcome, RunOutcome::failed);
            }
            deliver(std::move(result));
          });
}

void Session::deliver(CommandResult result) {
  // Queued: `done` may destroy this session (the next command starts), so
  // it runs from the event loop, never inside a continuation of ours or a
  // job's finish. The call is dropped only with the session, which the
  // runner destroys only after `done` or with itself.
  QMetaObject::invokeMethod(
      this,
      [done = std::move(done_), result = std::move(result)]() mutable {
        done(std::move(result));
      },
      Qt::QueuedConnection);
}

void Session::usage(const UsageError& error) {
  report(describe(error));
  finish(CommandResult{.outcome = RunOutcome::usage});
}

}  // namespace mov::cli::qt::detail
