// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// metocean-data's network commands in-process: start() with a
// NetworkRunner over a FakeTransport, the loop driven by
// mov::test::drive_until until the run calls back with its exit code.

#pragma once

#include <QThread>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include "mov/cli/qt/runner.hpp"
#include "mov/cli/run.hpp"
#include "mov/cli/series_output.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"

namespace mov::cli::test {

using mov::test::providers::FakeAnswer;
using mov::test::providers::FakeLog;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;

/// What QtCli::interrupt_on_stderr leaves in the error text where it
/// interrupted: whatever follows was written after the interrupt.
inline constexpr std::string_view interrupt_marker = "[interrupt]\n";

struct QtRun {
  int code{-1};
  std::string out;
  std::string err;
  std::shared_ptr<FakeLog> log;
  /// Exchanges still open when the command had ended, before the runner
  /// went (with settle_exchanges(), after the loop ran on until none was
  /// left or 30 s passed): what the command itself failed to cancel.
  std::size_t live_after_run{0};
};

class QtCli {
 public:
  QtCli(FakeTransport::Script script, std::filesystem::path cache_dir)
      : script_{std::move(script)}, cache_dir_{std::move(cache_dir)} {}

  QtCli& options(providers::NetworkOptions o) {
    options_ = std::move(o);
    return *this;
  }
  QtCli& env_key(std::string key) {
    env_key_ = std::move(key);
    return *this;
  }
  /// The interrupt arrives once the transport has started `n` requests.
  QtCli& interrupt_after(std::size_t n) {
    interrupt_after_ = n;
    return *this;
  }

  /// The interrupt arrived before the command started (SIGINT while the
  /// start was queued).
  QtCli& interrupted_before_start() {
    interrupted_before_start_ = true;
    return *this;
  }

  /// The interrupt arrives while the writer queue works, before the runner
  /// hears of it: once a request has started, the first poll of the flag
  /// from a thread other than the main one sets it (the fetches' own tasks
  /// poll their job's flag, not this one).
  QtCli& interrupt_in_writer() {
    interrupt_in_writer_ = true;
    return *this;
  }

  /// Once the command has ended, runs the loop on until no exchange is
  /// open (at most 30 s) before the runner goes, so live_after_run shows
  /// what the command left open rather than what the runner's teardown
  /// would abort.
  QtCli& settle_exchanges() {
    settle_exchanges_ = true;
    return *this;
  }

  /// The interrupt arrives from inside the first write to standard error that
  /// starts with `prefix` (after it, and `interrupt_marker` is appended).
  QtCli& interrupt_on_stderr(std::string prefix) {
    interrupt_on_stderr_ = std::move(prefix);
    return *this;
  }

  /// Whether standard error is a terminal (`--progress=auto`); default no.
  QtCli& terminal(bool is_terminal) {
    terminal_ = is_terminal;
    return *this;
  }

  /// Writes a fetch's file output in place of write_series.
  QtCli& writer(qt::WriteSeries w) {
    writer_ = std::move(w);
    return *this;
  }

  [[nodiscard]] QtRun run(const std::vector<std::string>& args) const {
    using namespace std::chrono_literals;
    QtRun result;
    auto transport_log = std::make_shared<std::shared_ptr<FakeLog>>();
    auto flag = std::make_shared<std::atomic<bool>>(interrupted_before_start_);
    auto armed = std::make_shared<std::atomic<bool>>(false);
    FakeTransport::Script script = script_;
    if (interrupt_in_writer_) {
      script = [inner = script_, armed](const providers::HttpRequest& r) {
        armed->store(true);
        return inner(r);
      };
    }
    const QThread* main_thread = QThread::currentThread();
    {
      qt::NetworkRunner runner{qt::RunnerConfig{
          .network = options_,
          .transport =
              [script, transport_log] {
                auto t = std::make_unique<FakeTransport>(script);
                *transport_log = t->log();
                return t;
              },
          .cache_dir = cache_dir_,
          .env_key = env_key_,
          .interrupted = core::StopToken{[flag, armed, main_thread] {
            if (armed->load() and QThread::currentThread() != main_thread) {
              flag->store(true);
            }
            return flag->load();
          }},
          .now =
              [] {
                return std::chrono::sys_days{std::chrono::year{2026} / 10 /
                                             16} +
                       std::chrono::hours{12};
              },
          .write_series =
              writer_ ? writer_ : qt::WriteSeries{cli::write_series}}};
      const Services services{
          .write_stdout = [&result](std::string_view bytes)
              -> std::expected<void, std::error_code> {
            result.out += bytes;
            return {};
          },
          .write_stderr =
              [&](std::string_view s) {
                result.err += s;
                if (interrupt_on_stderr_ and not flag->load() and
                    s.starts_with(*interrupt_on_stderr_)) {
                  flag->store(true);
                  result.err += interrupt_marker;
                  runner.interrupt();
                }
              },
          .interrupted = core::StopToken{[flag] { return flag->load(); }},
          .now = [] { return std::chrono::sys_seconds{}; },
          .start_network = runner.starter(),
          .stderr_is_terminal = [terminal = terminal_] { return terminal; }};
      const std::vector<std::string_view> views{args.begin(), args.end()};
      std::optional<int> code;
      start(views, services, [&code](int c) { code = c; });
      const bool done = mov::test::drive_until(
          [&] {
            if (interrupt_after_ and *transport_log and not flag->load() and
                (*transport_log)->requests.size() >= *interrupt_after_) {
              flag->store(true);
              runner.interrupt();
            }
            return code.has_value();
          },
          60s);
      REQUIRE(done);
      result.code = mov::test::must(code);
      if (settle_exchanges_ and *transport_log) {
        std::ignore = mov::test::drive_until(
            [&] { return (*transport_log)->live == 0; }, 30s);
      }
      result.live_after_run = *transport_log ? (*transport_log)->live : 0;
    }
    mov::test::flush_deferred_deletes();
    CHECK(providers::Network::live_jobs() == 0);
    result.log = *transport_log;
    return result;
  }

 private:
  FakeTransport::Script script_;
  std::filesystem::path cache_dir_;
  providers::NetworkOptions options_{};
  std::optional<std::string> env_key_{};
  std::optional<std::size_t> interrupt_after_{};
  bool interrupted_before_start_{false};
  bool interrupt_in_writer_{false};
  bool settle_exchanges_{false};
  std::optional<std::string> interrupt_on_stderr_{};
  bool terminal_{false};
  qt::WriteSeries writer_{};
};

}  // namespace mov::cli::test
