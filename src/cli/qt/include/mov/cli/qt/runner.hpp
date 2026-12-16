// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Qt edge of metocean-data (docs/providers-design.md section 9.2): runs
// `fetch` and `stations` on the event loop of the one QCoreApplication,
// through the providers. main() makes one runner, hands start_network()
// to run(), and calls interrupt() when SIGINT arrives (InterruptWake);
// the tests make one over a FakeTransport.

#pragma once

#include <QObject>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "mov/cli/network_command.hpp"
#include "mov/cli/run.hpp"
#include "mov/cli/series_output.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/providers/transport.hpp"

namespace mov::cli::qt {

namespace detail {
class Session;
}  // namespace detail

/// How a fetch's file output is written: write_series (series_output.hpp).
using WriteSeries =
    std::function<Written(const FileOutput&, const SeriesData&,
                          std::chrono::sys_seconds, const core::StopToken&)>;

/// What a runner is made of.
struct RunnerConfig {
  /// The options of each command's Network. The program turns the result
  /// cache off: a command asks for each request once.
  providers::NetworkOptions network{};
  /// The transport of the run's Network (QnamTransport in the program).
  std::function<std::unique_ptr<providers::Transport>()> transport;
  /// Where the station catalog cache lives (CatalogStore).
  std::filesystem::path cache_dir;
  /// MOV_USGS_API_KEY, when set; --api-key-file wins over it.
  std::optional<std::string> env_key{};
  /// The interrupt flag; the writers stop on it.
  core::StopToken interrupted{};
  /// What a station netCDF file records as its creation.
  std::function<std::chrono::sys_seconds()> now;
  /// Writes a fetch's file output, on the writer queue (the tests put a
  /// writer that throws, fails or is interrupted here).
  WriteSeries write_series = cli::write_series;
};

/// Runs one network command at a time, on the thread it lives on.
class NetworkRunner final : public QObject {
 public:
  explicit NetworkRunner(RunnerConfig config, QObject* parent = nullptr);
  NetworkRunner(const NetworkRunner&) = delete;
  NetworkRunner& operator=(const NetworkRunner&) = delete;
  NetworkRunner(NetworkRunner&&) = delete;
  NetworkRunner& operator=(NetworkRunner&&) = delete;
  ~NetworkRunner() override;

  /// Starts the command; `done` is called once, later, from the event
  /// loop (or now, for a usage error found before anything starts). The
  /// reporter must stay valid until then.
  void start(const NetworkAction& action, const Reporter& reporter,
             std::function<void(CommandResult)> done);

  /// The interrupt: every pending fetch is cancelled (cancelChain), and the
  /// command ends as soon as nothing it started is still running (an
  /// output being written stops on the flag, then ends the command).
  /// Does nothing when idle.
  void interrupt();

  /// start() as Services::start_network.
  [[nodiscard]] StartNetwork starter();

 private:
  RunnerConfig config_;
  // The writes of outputs and cassettes, one at a time (netCDF-C is not
  // thread-safe).
  providers::SerialQueue writer_;
  // Declared before the session: destroyed after it, so the session's
  // pending futures are cancelled before their jobs' Network goes.
  std::unique_ptr<providers::Network> network_;
  std::unique_ptr<detail::Session> session_;
};

}  // namespace mov::cli::qt
