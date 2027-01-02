// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <random>

#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/gate.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/forward_clock.hpp"
#include "mov/providers/transport.hpp"
#include "mov/providers/user_agent.hpp"

namespace mov::providers {

namespace detail {
class JobBase;
class ResultCache;
struct NetworkAccess;
}  // namespace detail

/// What a provider fetch returns through its future.
template <class V>
using Result = std::expected<fetch::Fetched<V>, fetch::Failure>;

/// What a fetch does with the results of before, which the Network keeps.
enum class CacheUse : std::uint8_t {
  read,  ///< takes the one of its request, and sends nothing
  /// Sends, and replaces that one; when it fails, the older one stays. Only
  /// one younger than the service's update interval is taken all the same
  renew,
};

/// How one fetch runs: the app's interactive fetches are strict with no
/// timeout (the user cancels, and app::SelectionFetch stops a fetch after
/// 120 s without progress: docs/gui-design.md §4.3); the CLI's `--partial`
/// is lenient and its `--timeout` the timeout; catalog refreshes and the
/// update check are background.
struct FetchOptions {
  fetch::Priority priority = fetch::Priority::interactive;
  fetch::Strictness strictness = fetch::Strictness::strict;
  /// From the fetch's start, on the Network's clock: past it the fetch fails
  /// DeadlineExceeded. A sleep of the computer counts, and so does a wall
  /// clock that is set ahead (ForwardClock).
  std::optional<std::chrono::milliseconds> timeout = std::nullopt;
  /// The Network's (NetworkOptions::retry) when absent.
  std::optional<fetch::RetryPolicy> retry = std::nullopt;
  CacheUse cache = CacheUse::read;
  /// The span, when the request's range is the latest one before now. Its
  /// instants move on every minute, so a result of it is kept under the span:
  /// the same question some minutes later finds it.
  std::optional<core::Latest> latest = std::nullopt;
};

struct NetworkOptions {
  fetch::RetryPolicy retry = fetch::RetryPolicy::defaults();
  QString user_agent = default_user_agent();
  /// The result cache's bound (§6.5): estimated bytes and entries. Either
  /// 0 turns the cache off: nothing is copied for it (the CLI, whose
  /// Network serves one command, never asks twice).
  std::size_t cache_bytes = std::size_t{256} << 20;
  std::size_t cache_entries = 64;
  /// The clock's reading when the Network is made (the system clock when
  /// absent). It never goes back (ForwardClock), so the gate's spacing,
  /// cool-downs and timeouts are monotonic. Set for replays and tests whose
  /// plans depend on `now` (NDBC's sources, the cache's fresh-data rule).
  std::optional<core::Time> clock_start = std::nullopt;
  /// What the clock reads, for tests that move the time.
  ClockSources clock_sources = {};
  /// In place of every origin's update interval, for tests: no service that
  /// is asked today has one.
  std::optional<std::chrono::milliseconds> update_interval = std::nullopt;
};

/// The fetches' hub (docs/providers-design.md §6.1), on the thread that
/// runs the event loop: the app has one for the process, on the GUI thread;
/// the CLI's NetworkRunner makes one per command, on the main thread. Every Qt
/// object of a fetch lives on its thread and every provider's fetch() is called
/// there; what crosses to the pool is values only. It owns, in destruction
/// order: the jobs (cancelled and destroyed first), the result cache, the
/// origin gate, the API key, the transport (last).
class Network final : public QObject {
 public:
  Network(NetworkOptions options, std::unique_ptr<Transport> transport,
          QObject* parent = nullptr);
  Network(const Network&) = delete;
  Network& operator=(const Network&) = delete;
  Network(Network&&) = delete;
  Network& operator=(Network&&) = delete;
  ~Network() override;

  /// The USGS API key, attached as X-Api-Key to requests to Origin::usgs
  /// and to no other origin. With a key the USGS gate admits more exchanges
  /// at once, from now: queued tickets and cool-downs are kept.
  void set_usgs_key(std::optional<ApiKey> key);

  [[nodiscard]] const NetworkOptions& options() const noexcept {
    return options_;
  }

  /// Jobs alive in the process: 0 once every fetch has finished and the
  /// deferred deletions ran (the tests' check that no job leaks).
  [[nodiscard]] static std::size_t live_jobs() noexcept;

 private:
  friend struct detail::NetworkAccess;

  /// Admits what the gate allows: each admitted exchange starts.
  void dispatch(const std::vector<fetch::Admit>& admits);
  /// After every call on the gate: the jobs see whether their hosts are held,
  /// and the wake timer is set to the gate's next_wake().
  void after_gate();
  [[nodiscard]] core::Time now() const { return clock_.now(); }

  NetworkOptions options_;
  ForwardClock clock_;
  std::unique_ptr<Transport> transport_;
  std::optional<ApiKey> key_;
  fetch::OriginGate gate_;
  QTimer wake_;
  std::unique_ptr<detail::ResultCache> cache_;
  std::mt19937_64 jitter_;
  std::uint32_t next_job_ = 0;
  std::map<fetch::JobId, std::unique_ptr<detail::JobBase>> jobs_;
};

}  // namespace mov::providers
