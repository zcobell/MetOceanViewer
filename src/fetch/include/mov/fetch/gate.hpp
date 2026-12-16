// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The admission gate (docs/providers-design.md §5.3, §6.3): which queued
// exchange of which job may start now, per host (host_of the exchange's
// origin). A second pure state machine beside the fetch machine; the
// providers' Network drives it (feeds the calls, starts what it admits, sets
// a timer for next_wake()).

#include <algorithm>
#include <array>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/fetch/origin.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/steps.hpp"

namespace mov::fetch {

/// A job the gate serves (one fetch, or one stage chain).
struct JobId {
  std::uint32_t value;
  friend constexpr auto operator<=>(JobId, JobId) = default;
};

/// An exchange waiting for admission.
struct Ticket {
  JobId job;
  ExchangeId exchange;
  Origin origin;
  Priority priority;
  friend constexpr bool operator==(Ticket, Ticket) = default;
};

/// Start this exchange now.
struct Admit {
  JobId job;
  ExchangeId exchange;
  friend constexpr bool operator==(Admit, Admit) = default;
};

/// Per host (policy(Host, KeyPresence)), whichever of its origins a ticket
/// is for: at most max_in_flight exchanges at once, starts at least
/// min_spacing apart, none during a cool-down. Interactive tickets go ahead
/// of background ones, but after `background_after` interactive admissions
/// in a row with background work waiting, one background ticket goes, so
/// background still progresses. So a 429 from either CO-OPS API pauses
/// both, and an interactive coops_data ticket goes ahead of a background
/// coops_metadata one.
/// Within a class the jobs take turns (round-robin), each job's tickets in
/// the order they were queued.
///
/// Every call takes `now` (a feed that goes back in time is taken as the
/// latest seen) and returns what it admits. After any call, nothing the
/// rules allow is left waiting; next_wake() says when spacing or a
/// cool-down next lets a waiting ticket go, so the driver ticks then.
class OriginGate {
 public:
  explicit OriginGate(KeyPresence key, std::uint8_t background_after = 4)
      : key_{key}, background_after_{background_after} {}

  /// Queues a ticket (a repeated one is ignored).
  [[nodiscard]] std::vector<Admit> enqueue(Ticket t, core::Time now);

  /// The exchange is over (completed, failed, or aborted in flight), or a
  /// queued one is withdrawn (aborted before it started): its place is free.
  [[nodiscard]] std::vector<Admit> release(JobId job, ExchangeId exchange,
                                           core::Time now);

  /// Every ticket of the job, queued or in flight, is withdrawn.
  [[nodiscard]] std::vector<Admit> abort_job(JobId job, core::Time now);

  /// The origin's host holds its tickets for `pause` from now (the longest
  /// cool-down wins).
  [[nodiscard]] std::vector<Admit> cool_down(Origin origin,
                                             std::chrono::milliseconds pause,
                                             core::Time now);

  /// Time passed: admits what spacing or a cool-down held back.
  [[nodiscard]] std::vector<Admit> tick(core::Time now);

  /// The key presence changed (policy(Host, KeyPresence)): queues, tickets
  /// in flight and cool-downs stay; admits what the new limits allow. With
  /// fewer places than now in flight, nothing more starts until enough end.
  [[nodiscard]] std::vector<Admit> set_key(KeyPresence key, core::Time now);

  /// When a waiting ticket next becomes admissible by the clock alone (not
  /// by a release); nullopt when none is waiting on the clock.
  [[nodiscard]] std::optional<core::Time> next_wake() const;

  /// Exchanges of a host in flight, and waiting.
  [[nodiscard]] std::size_t in_flight(Host host) const;
  [[nodiscard]] std::size_t queued(Host host) const;

 private:
  using Key = std::pair<JobId, ExchangeId>;

  /// One priority class of one host: per job, its tickets in order, and
  /// the jobs' turn order.
  struct ClassQueue {
    std::map<JobId, std::deque<ExchangeId>> tickets;
    std::deque<JobId> turn;

    [[nodiscard]] bool empty() const { return turn.empty(); }
    void push(JobId job, ExchangeId exchange);
    /// The next job's first ticket; the job goes to the back of the turn.
    [[nodiscard]] Key pop();
    /// Removes one ticket; true if it was queued here.
    bool remove(JobId job, ExchangeId exchange);
    /// Removes a job's tickets.
    void remove_job(JobId job);
    [[nodiscard]] std::size_t size() const;
  };

  struct HostState {
    ClassQueue interactive;
    ClassQueue background;
    std::set<Key> in_flight;
    std::optional<core::Time> last_start;
    core::Time cool_until{core::Time::min()};
    std::uint32_t interactive_streak = 0;
  };

  [[nodiscard]] HostState& state(Host host) {
    return hosts_[static_cast<std::size_t>(std::to_underlying(host))];
  }
  [[nodiscard]] const HostState& state(Host host) const {
    return hosts_[static_cast<std::size_t>(std::to_underlying(host))];
  }

  /// The earliest time spacing and the cool-down allow a start at `h`.
  [[nodiscard]] core::Time ready_at(Host h) const;
  /// Admits at every host what the rules allow at now.
  [[nodiscard]] std::vector<Admit> pump(core::Time now);
  void pump_host(Host h, core::Time now, std::vector<Admit>& out);
  [[nodiscard]] core::Time advance(core::Time now) {
    latest_ = std::max(latest_, now);
    return latest_;
  }

  KeyPresence key_;
  std::uint8_t background_after_;
  std::array<HostState, every_host.size()> hosts_{};
  /// Where each ticket is: its host, while queued or in flight.
  std::map<Key, Host> where_;
  core::Time latest_{core::Time::min()};
};

}  // namespace mov::fetch
