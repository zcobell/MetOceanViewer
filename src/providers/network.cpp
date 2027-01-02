// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/network.hpp"

#include <QByteArray>
#include <QObject>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <memory>
#include <optional>
#include <random>
#include <utility>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/gate.hpp"
#include "mov/fetch/origin.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/error.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/providers/detail/job.hpp"
#include "mov/providers/detail/result_cache.hpp"
#include "mov/providers/transport.hpp"
#include "mov/providers/url.hpp"

namespace mov::providers {

namespace {

std::atomic<std::size_t> live_job_count{0};

[[nodiscard]] fetch::KeyPresence presence(const std::optional<ApiKey>& key) {
  return key ? fetch::KeyPresence::present : fetch::KeyPresence::none;
}

}  // namespace

// ---- jobs
// ---------------------------------------------------------------------

namespace detail {

JobBase::JobBase(Network& network, fetch::JobId id)
    : network_{network}, id_{id} {
  ++live_job_count;
}

JobBase::~JobBase() { --live_job_count; }

std::size_t JobBase::live() noexcept { return live_job_count.load(); }

void NetworkAccess::add(Network& n, std::unique_ptr<JobBase> job) {
  const fetch::JobId id = job->id();
  n.jobs_.emplace(id, std::move(job));
}

void NetworkAccess::retire(Network& n, fetch::JobId job) {
  auto node = n.jobs_.extract(job);
  n.dispatch(n.gate_.abort_job(job, n.now()));
  n.after_gate();
  if (node) {
    // Deleted when the loop next runs: the job is still on the stack.
    node.mapped().release()->deleteLater();
  }
}

void NetworkAccess::enqueue(Network& n, fetch::Ticket ticket) {
  n.dispatch(n.gate_.enqueue(ticket, n.now()));
  n.after_gate();
}

void NetworkAccess::release(Network& n, fetch::JobId job,
                            fetch::ExchangeId id) {
  n.dispatch(n.gate_.release(job, id, n.now()));
  n.after_gate();
}

void NetworkAccess::cool_down(Network& n, fetch::Origin origin,
                              std::chrono::milliseconds pause,
                              fetch::PauseFrom from) {
  n.dispatch(n.gate_.cool_down(origin, pause, from, n.now()));
  n.after_gate();
}

std::chrono::milliseconds NetworkAccess::held_for(const Network& n,
                                                  fetch::Host host) {
  return n.gate_.held_for(host);
}

void NetworkAccess::heard(Network& n, fetch::Origin origin,
                          fetch::JobId listener) {
  for (const auto& [id, job] : n.jobs_) {
    if (id != listener) {
      job->host_heard(fetch::host_of(origin));
    }
  }
}

HttpRequest NetworkAccess::request(const Network& n,
                                   const fetch::WireRequest& wire,
                                   fetch::Origin origin) {
  HttpRequest r{.url = to_qurl(wire.target),
                .origin = origin,
                .user_agent = n.options_.user_agent.toUtf8()};
  // The key goes where the origin's row says, which is never over http,
  // decided by the URL the request goes to; the spec's origin agrees (a
  // fetch test checks every spec).
  Q_ASSERT_X(io::wire::origin_of(wire.target) == origin, "fetch",
             "a target's origin is its URL's");
  if (n.key_ and io::wire::takes_usgs_key(
                     io::wire::row_of(io::wire::origin_of(wire.target)))) {
    r.api_key = n.key_;
  }
  r.if_none_match = wire.if_none_match;
  return r;
}

Exchange NetworkAccess::start(Network& n, HttpRequest request,
                              QObject* receiver, Transport::Done done,
                              Transport::Received received) {
  return n.transport_->start(std::move(request), receiver, std::move(done),
                             std::move(received));
}

}  // namespace detail

// ---- the network
// --------------------------------------------------------------

Network::Network(NetworkOptions options, std::unique_ptr<Transport> transport,
                 QObject* parent)
    : QObject{parent},
      options_{std::move(options)},
      base_{options_.clock_start.value_or(
          std::chrono::time_point_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now()))},
      transport_{std::move(transport)},
      gate_{fetch::KeyPresence::none},
      cache_{std::make_unique<detail::ResultCache>(options_.cache_bytes,
                                                   options_.cache_entries)},
      jitter_{std::random_device{}()} {
  wake_.setSingleShot(true);
  QObject::connect(&wake_, &QTimer::timeout, this, [this] {
    dispatch(gate_.tick(now()));
    after_gate();
  });
}

Network::~Network() {
  // Jobs first: each aborts its exchanges (through the transport, still
  // alive) and cancels its promise. Taken out of jobs_ first, so nothing a
  // shut-down triggers finds a half-destroyed map.
  auto jobs = std::move(jobs_);
  jobs_.clear();
  for (auto& entry : jobs) {
    entry.second->shut_down();
  }
  jobs.clear();
}

void Network::set_usgs_key(std::optional<ApiKey> key) {
  const bool changed = presence(key) != presence(key_);
  key_ = std::move(key);
  if (changed) {
    dispatch(gate_.set_key(presence(key_), now()));
    after_gate();
  }
}

std::size_t Network::live_jobs() noexcept { return detail::JobBase::live(); }

void Network::dispatch(const std::vector<fetch::Admit>& admits) {
  for (const fetch::Admit& a : admits) {
    const auto it = jobs_.find(a.job);
    if (it != jobs_.end()) {
      it->second->admitted(a.exchange);
    }
  }
}

void Network::after_gate() {
  for (const auto& entry : jobs_) {
    entry.second->gate_changed();
  }
  const auto wake = gate_.next_wake();
  if (not wake) {
    wake_.stop();
    return;
  }
  const auto delay = std::max(std::chrono::milliseconds{0}, *wake - now());
  wake_.start(delay);
}

core::Time Network::now() const {
  return base_ + std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() - created_);
}

}  // namespace mov::providers
