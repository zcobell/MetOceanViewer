// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// One network command's run (private to the Qt edge of the CLI).

#pragma once

#include <QFuture>
#include <QObject>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/describe.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/qt/recording_transport.hpp"
#include "mov/cli/qt/runner.hpp"
#include "mov/cli/run.hpp"
#include "mov/cli/selection.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/text_file.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/providers/take_finished.hpp"

namespace mov::cli::qt::detail {

/// How a write on the writer queue ended: what to report, in order, and the
/// run's result.
struct Ending {
  std::vector<Diagnostic> diagnostics;
  CommandResult result;
};

/// What every session uses; the pointers outlive the session.
struct RunContext {
  providers::Network* network;
  const RunnerConfig* config;
  const Reporter* reporter;
  providers::SerialQueue* writer;
  /// Whether the USGS requests carry a key (shown redacted by --dry-run).
  bool has_key{false};
  /// Set with --record-cassette: what the transport records, and where.
  std::shared_ptr<Recording> recording{};
  std::optional<std::filesystem::path> cassette_dir{};
};

/// The catalog a command selects from, and how to name it in a message.
template <io::CatalogProvider P>
struct CatalogInUse {
  io::Catalog<P> catalog;
  std::string name;
  std::vector<Diagnostic> warnings;
};

template <io::CatalogProvider P>
using CatalogLoad = std::expected<CatalogInUse<P>, Diagnostic>;

inline constexpr std::uintmax_t max_stations_file_bytes = std::uintmax_t{1}
                                                          << 20;

/// on_throw for providers::run_guarded: the value `make` builds from the
/// Diagnostic of what was thrown (thrown_diagnostic). Both are built here,
/// before the task starts, so the out-of-memory path allocates nothing:
/// on_throw only moves the matching one out.
template <class Make>
[[nodiscard]] auto diagnosed(Make make) {
  using R = std::invoke_result_t<Make&, Diagnostic>;
  static_assert(std::is_nothrow_move_constructible_v<R>);
  return [out_of_memory = make(thrown_diagnostic(fetch::Thrown::out_of_memory)),
          other = make(thrown_diagnostic(fetch::Thrown::other))](
             fetch::Thrown thrown) mutable noexcept -> R {
    switch (thrown) {
      case fetch::Thrown::out_of_memory:
        return std::move(out_of_memory);
      case fetch::Thrown::other:
        break;
    }
    return std::move(other);
  };
}

/// Runs `task` on the writer queue through providers::run_guarded: an
/// exception becomes `make(<its Diagnostic>)` (diagnosed), so nothing
/// escapes the writer's thread. A writer task stops on the run's interrupt
/// flag, which it captures; the task's own stop is never used here.
template <class Task, class Make>
[[nodiscard]] auto write_guarded(providers::SerialQueue& writer, Task task,
                                 Make make)
    -> QFuture<std::invoke_result_t<Task&>> {
  return providers::run_guarded(
             writer, providers::SerialQueue::Priority::normal,
             [task = std::move(task)](
                 const core::StopToken& /*unused*/) mutable { return task(); },
             diagnosed(std::move(make)))
      .result;
}

/// One command's run. A QObject so that it is the context of its own
/// continuations (then(this, ...)): destroying it, when the runner starts
/// another command or goes, drops every continuation still queued. Each
/// continuation takes its future and moves the result out (take_finished;
/// data_providers.hpp).
class Session : public QObject {
 public:
  Session(RunContext context, std::function<void(CommandResult)> done);
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;
  Session(Session&&) = delete;
  Session& operator=(Session&&) = delete;
  ~Session() override;

  virtual void begin() = 0;

  /// The interrupt: cancels what is pending (cancel_pending), then ends the
  /// run as interrupted, unless a write is in progress: that stops on the
  /// flag and ends the run itself (write_then).
  void interrupt();

 protected:
  /// Where the run is. A write's continuation ends the run, interrupted
  /// or not: an interrupt during the write only cancels what is pending.
  enum class Phase : std::uint8_t {
    running,  ///< loading, fetching
    writing,  ///< a write_then task is on the writer queue
    done,     ///< finished (a recording may still be saving)
  };

  /// Cancels every fetch the session has pending (KeptChain::cancel on the
  /// chains it keeps).
  /// A catalog load is not held or cancelled: a --catalog read polls the
  /// stop flag, the store's read is short, and the load's continuation is
  /// dropped with the session or returns at once once the run has finished.
  virtual void cancel_pending() = 0;

  [[nodiscard]] bool running() const noexcept {
    return phase_ == Phase::running;
  }
  /// Whether the user asked the run to stop: the flag, which decides
  /// between interrupted and failed (an interrupt may arrive before the
  /// runner hears of it).
  [[nodiscard]] bool interrupted() const {
    return ctx_.config->interrupted.stop_requested();
  }

  /// Ends the run, once: saves the recording first when there is one (and
  /// the run was not interrupted), then calls `done`, queued.
  void finish(CommandResult result);
  /// Reports a usage error and ends the run with it.
  void usage(const UsageError& error);
  void report(const Diagnostic& diagnostic) const {
    ctx_.reporter->report(diagnostic);
  }

  /// Runs `task` (which returns an Ending) on the writer queue, then reports
  /// its diagnostics and ends the run with its result. An exception in the
  /// task is a failed run with its Diagnostic. The task polls the flag;
  /// the run is interrupted when the flag says so and nothing was
  /// committed (run.cpp decides the exit code the same way).
  template <class Task>
  void write_then(Task task) {
    phase_ = Phase::writing;
    std::ignore =
        write_guarded(*ctx_.writer, std::move(task), [](Diagnostic d) {
          return Ending{.diagnostics = {std::move(d)},
                        .result = CommandResult{.outcome = RunOutcome::failed}};
        }).then(this, [this](QFuture<Ending> f) {
          end_with(providers::take_finished(f));
        });
  }

  /// Reports the load's warnings; when it failed, reports that and ends
  /// the run (failed), or, when the flag stopped it, ends the run as
  /// interrupted with nothing reported. Whether the catalog is there to use.
  template <io::CatalogProvider P>
  [[nodiscard]] bool accept(const CatalogLoad<P>& loaded) {
    if (not loaded and interrupted()) {
      finish(CommandResult{.outcome = RunOutcome::interrupted});
      return false;
    }
    if (not loaded) {
      report(loaded.error());
      finish(CommandResult{.outcome = RunOutcome::failed});
      return false;
    }
    for (const Diagnostic& d : loaded->warnings) {
      report(d);
    }
    return true;
  }

  /// The selection with its stations file read (a small file, read once
  /// before anything starts), or nullopt: reading or parsing the file
  /// failed, which was reported and finished the run.
  template <io::CatalogProvider P>
  std::optional<ResolvedSelection<P>> resolve_or_finish(
      const Selection<P>& selection, HelpTopic topic) {
    return std::visit(
        core::Overloaded{
            [&](const StationsFile& file)
                -> std::optional<ResolvedSelection<P>> {
              return read_stations_file<P>(file, topic);
            },
            [](const auto& other) -> std::optional<ResolvedSelection<P>> {
              return ResolvedSelection<P>{other};
            }},
        selection);
  }

  RunContext ctx_;

 private:
  /// The write's diagnostics reported, then the run ended with its result
  /// (a write cancelled by the flag reports nothing).
  void end_with(Ending ending);
  void deliver(CommandResult result);

  template <io::CatalogProvider P>
  std::optional<ResolvedSelection<P>> read_stations_file(
      const StationsFile& file, HelpTopic topic) {
    // A list of ids: 1 MiB is tens of thousands of stations.
    auto text = io::read_text_file(
        file.path,
        io::ReadContext{.limits = {.max_text_bytes = max_stations_file_bytes}});
    if (not text) {
      report(describe(text.error(), file.path));
      finish(CommandResult{.outcome = RunOutcome::failed});
      return std::nullopt;
    }
    auto ids = parse_stations_file<P>(*text);
    if (not ids) {
      usage(usage_error(ids.error(), file.path, topic));
      return std::nullopt;
    }
    return ResolvedSelection<P>{*std::move(ids)};
  }

  std::function<void(CommandResult)> done_;
  Phase phase_{Phase::running};
};

[[nodiscard]] std::unique_ptr<Session> fetch_session(
    RunContext context, FetchCommand command,
    std::function<void(CommandResult)> done);
[[nodiscard]] std::unique_ptr<Session> stations_session(
    RunContext context, StationsCommand command,
    std::function<void(CommandResult)> done);

// ---- shared steps (defined in runner.cpp) -----------------------------------

/// The run's clock: NetworkOptions::clock_start (replays, tests), else the
/// system clock.
[[nodiscard]] core::Time clock_of(const RunnerConfig& config);

/// `file` when given (--catalog), else the store's (the snapshot compiled
/// in, or the newer cache). Read on the pool; the future is consumed with
/// then(receiver, ...).
template <io::CatalogProvider P>
[[nodiscard]] QFuture<CatalogLoad<P>> load_catalog(
    QObject* receiver, const RunContext& context,
    const std::optional<std::filesystem::path>& file);

/// What a diagnostic is about: the message's prefix ("station 8729840")
/// and its subject ("8729840").
struct Label {
  std::string text;
  std::string subject;
};

/// "station 8729840", "8729840".
[[nodiscard]] Label station_label(std::string_view station);

/// "<label>: <message>" as an error or a warning.
[[nodiscard]] Diagnostic failure_diagnostic(Severity severity,
                                            const Label& label,
                                            const fetch::Failure& failure);
/// The trail's warnings, each with the label.
[[nodiscard]] std::vector<Diagnostic> trail_warnings(const Label& label,
                                                     const fetch::Trail& trail);

/// "station 8729840: <message>" as an error or a warning.
[[nodiscard]] Diagnostic station_diagnostic(Severity severity,
                                            std::string_view station,
                                            const fetch::Failure& failure);
/// The fetch's warnings, each with the station.
[[nodiscard]] std::vector<Diagnostic> station_warnings(
    std::string_view station, const fetch::Trail& trail);

}  // namespace mov::cli::qt::detail
