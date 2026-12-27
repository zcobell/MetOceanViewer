// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/fetch/gate.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/core/total_size.hpp"
#include "mov/fetch/origin.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/steps.hpp"

namespace mov::fetch {

void OriginGate::ClassQueue::push(JobId job, ExchangeId exchange) {
  auto& mine = tickets[job];
  if (mine.empty()) {
    turn.push_back(job);
  }
  mine.push_back(exchange);
}

OriginGate::Key OriginGate::ClassQueue::pop() {
  const JobId job = turn.front();
  turn.pop_front();
  auto& mine = tickets.at(job);
  const ExchangeId exchange = mine.front();
  mine.pop_front();
  if (mine.empty()) {
    tickets.erase(job);
  } else {
    turn.push_back(job);
  }
  return {job, exchange};
}

bool OriginGate::ClassQueue::remove(JobId job, ExchangeId exchange) {
  const auto found = tickets.find(job);
  if (found == tickets.end()) {
    return false;
  }
  auto& mine = found->second;
  const auto it = std::ranges::find(mine, exchange);
  if (it == mine.end()) {
    return false;
  }
  mine.erase(it);
  if (mine.empty()) {
    remove_job(job);
  }
  return true;
}

void OriginGate::ClassQueue::remove_job(JobId job) {
  tickets.erase(job);
  std::erase(turn, job);
}

std::size_t OriginGate::ClassQueue::size() const {
  return core::total_size(tickets | std::views::values);
}

std::vector<Admit> OriginGate::enqueue(Ticket t, core::Time now) {
  const core::Time at = advance(now);
  const Key key{t.job, t.exchange};
  if (where_.contains(key)) {
    return pump(at);
  }
  const Host host = host_of(t.origin);
  where_.emplace(key, host);
  state(host)
      .classes[static_cast<std::size_t>(std::to_underlying(t.priority))]
      .push(t.job, t.exchange);
  return pump(at);
}

std::vector<Admit> OriginGate::release(JobId job, ExchangeId exchange,
                                       core::Time now) {
  const core::Time at = advance(now);
  const Key key{job, exchange};
  const auto found = where_.find(key);
  if (found != where_.end()) {
    HostState& s = state(found->second);
    if (s.in_flight.erase(key) == 0) {
      for (ClassQueue& queue : s.classes) {
        queue.remove(job, exchange);  // it is in one of them
      }
      s.forget_empty_turns();
    }
    where_.erase(found);
  }
  return pump(at);
}

std::vector<Admit> OriginGate::abort_job(JobId job, core::Time now) {
  const core::Time at = advance(now);
  for (HostState& s : hosts_) {
    for (ClassQueue& queue : s.classes) {
      queue.remove_job(job);
    }
    s.forget_empty_turns();
    std::erase_if(s.in_flight, [&](const Key& k) { return k.first == job; });
  }
  std::erase_if(where_,
                [&](const auto& entry) { return entry.first.first == job; });
  return pump(at);
}

std::vector<Admit> OriginGate::cool_down(Origin origin,
                                         std::chrono::milliseconds pause,
                                         PauseFrom from, core::Time now) {
  const core::Time at = advance(now);
  HostState& s = state(host_of(origin));
  const core::Time until =
      at + std::clamp(pause, std::chrono::milliseconds{0}, longest_host_pause);
  s.cool_until = std::max(s.cool_until, until);
  if (from == PauseFrom::server) {
    s.held_until = std::max(s.held_until, until);
  }
  return pump(at);
}

std::vector<Admit> OriginGate::tick(core::Time now) {
  return pump(advance(now));
}

std::vector<Admit> OriginGate::set_key(KeyPresence key, core::Time now) {
  key_ = key;
  return pump(advance(now));
}

core::Time OriginGate::ready_at(Host h) const {
  const HostState& s = state(h);
  const core::Time spaced = s.last_start
                                ? *s.last_start + policy(h, key_).min_spacing
                                : core::Time::min();
  return std::max(spaced, s.cool_until);
}

std::optional<core::Time> OriginGate::next_wake() const {
  // The earliest ready time of the hosts that wait for one: work queued,
  // room in flight, not ready yet.
  const auto held_until = [this](Host h) -> std::optional<core::Time> {
    const HostState& s = state(h);
    const bool room = s.in_flight.size() < policy(h, key_).max_in_flight;
    const core::Time ready = ready_at(h);
    if (s.waiting() and room and latest_ < ready) {
      return ready;
    }
    return std::nullopt;
  };
  const auto earlier = [](std::optional<core::Time> a,
                          std::optional<core::Time> b) {
    return a and b ? std::min(*a, *b) : (a ? a : b);
  };
  return std::ranges::fold_left(every_host | std::views::transform(held_until),
                                std::optional<core::Time>{}, earlier);
}

bool OriginGate::HostState::waiting() const {
  return not std::ranges::all_of(classes, &ClassQueue::empty);
}

void OriginGate::HostState::forget_empty_turns() {
  for (auto&& [queue, passed] : std::views::zip(classes, passed_over)) {
    if (queue.empty()) {
      passed = 0;
    }
  }
}

std::chrono::milliseconds OriginGate::held_for(Host host) const {
  // Compared first: held_until is Time::min() before any pause.
  const core::Time until = state(host).held_until;
  return latest_ < until ? until - latest_ : std::chrono::milliseconds{0};
}

std::size_t OriginGate::in_flight(Host host) const {
  return state(host).in_flight.size();
}

std::size_t OriginGate::queued(Host host) const {
  return std::ranges::fold_left(
      state(host).classes | std::views::transform(&ClassQueue::size),
      std::size_t{0}, std::plus{});
}

std::vector<Admit> OriginGate::pump(core::Time now) {
  std::vector<Admit> out;
  for (const Host h : every_host) {
    pump_host(h, now, out);
  }
  return out;
}

std::optional<std::size_t> OriginGate::next_class(const HostState& s) const {
  // The class passed over longest, of those due a turn (turn_after_); a class
  // not yet due counts as 0, so without one the first waiting, the most
  // urgent, goes.
  auto waiting = std::views::iota(std::size_t{0}, s.classes.size()) |
                 std::views::filter(
                     [&s](std::size_t i) { return not s.classes[i].empty(); });
  const auto next =
      std::ranges::max_element(waiting, {}, [this, &s](std::size_t i) {
        return s.passed_over[i] >= turn_after_ ? s.passed_over[i] : 0U;
      });
  return next == waiting.end() ? std::nullopt : std::optional{*next};
}

void OriginGate::pump_host(Host h, core::Time now, std::vector<Admit>& out) {
  HostState& s = state(h);
  const HostPolicy p = policy(h, key_);
  while (s.in_flight.size() < p.max_in_flight and now >= ready_at(h)) {
    const std::optional<std::size_t> turn = next_class(s);
    if (not turn) {
      return;
    }
    const Key key = s.classes[*turn].pop();
    s.passed_over[*turn] = 0;
    for (auto&& [queue, passed] : std::views::zip(s.classes, s.passed_over) |
                                      std::views::drop(*turn + 1)) {
      passed = queue.empty() ? 0 : passed + 1;
    }
    s.in_flight.insert(key);
    s.last_start = now;
    out.push_back(Admit{.job = key.first, .exchange = key.second});
  }
}

}  // namespace mov::fetch
