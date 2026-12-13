// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// One network command's run (private to the Qt edge of the CLI).

#pragma once

#include <QFuture>
#include <QObject>
#include <QThreadPool>
#include <chrono>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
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
#include "mov/fetch/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/text_file.hpp"
#include "mov/providers/network.hpp"

namespace mov::cli::qt::detail {

/// What every session uses; the pointers outlive the session.
struct RunContext {
  providers::Network* network;
  const RunnerConfig* config;
  const Reporter* reporter;
  QThreadPool* writer;
  /// Whether the USGS requests carry a key (shown redacted by --dry-run).
  bool has_key{false};
  /// Set with --record-cassette: what the transport records, and where.
  std::shared_ptr<Recording> recording{};
  std::optional<std::filesystem::path> cassette_dir{};
};

/// One command's run. A QObject so that it is the context of its own
/// continuations (then(this, ...)): destroying it, when the runner starts
/// another command or goes, drops every continuation still queued.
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

class Session : public QObject {
 public:
  Session(RunContext context, std::function<void(CommandResult)> done)
      : ctx_{std::move(context)}, done_{std::move(done)} {}
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;
  Session(Session&&) = delete;
  Session& operator=(Session&&) = delete;
  ~Session() override = default;

  virtual void begin() = 0;
  virtual void interrupt() = 0;

 protected:
  /// Ends the run, once: saves the recording first when there is one (and
  /// the run was not interrupted), then calls `done`.
  void finish(CommandResult result);
  /// Reports a usage error and ends the run with it.
  void usage(const UsageError& error);
  void report(const Diagnostic& diagnostic) const {
    ctx_.reporter->report(diagnostic);
  }
  [[nodiscard]] bool finished() const noexcept { return finished_; }

  /// Reports the load's warnings; when it failed, reports that and ends
  /// the run (failed). Whether the catalog is there to use.
  template <io::CatalogProvider P>
  [[nodiscard]] bool accept(const CatalogLoad<P>& loaded) {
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
  /// before anything starts); nullopt when that failed, reported and
  /// finished.
  template <io::CatalogProvider P>
  std::optional<ResolvedSelection<P>> resolve(const Selection<P>& selection,
                                              HelpTopic topic) {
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
  void deliver(CommandResult result);

  template <io::CatalogProvider P>
  std::optional<ResolvedSelection<P>> read_stations_file(
      const StationsFile& file, HelpTopic topic) {
    // A list of ids: 1 MiB is tens of thousands of stations.
    auto text = io::read_text_file(
        file.path, io::ReadLimits{.max_text_bytes = max_stations_file_bytes});
    if (not text) {
      report(describe(io::Error{text.error()}, file.path));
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
  bool finished_{false};
};

[[nodiscard]] std::unique_ptr<Session> fetch_session(
    RunContext context, FetchCommand command,
    std::function<void(CommandResult)> done);
[[nodiscard]] std::unique_ptr<Session> stations_session(
    RunContext context, StationsCommand command,
    std::function<void(CommandResult)> done);

// ---- shared steps -----------------------------------------------------------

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
/// Whether a lenient fetch left some of its units out.
[[nodiscard]] bool lost_units(const fetch::Trail& trail) noexcept;

}  // namespace mov::cli::qt::detail
