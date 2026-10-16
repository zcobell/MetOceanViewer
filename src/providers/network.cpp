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

#include "job.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/gate.hpp"
#include "mov/fetch/origin.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/io/error.hpp"
#include "mov/providers/transport.hpp"
#include "mov/providers/url.hpp"
#include "result_cache.hpp"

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

fetch::Error task_failure(const std::exception& e) {
  return fetch::Error{
      io::ParseError::make(io::ParseErrc::too_large, {.line = 1}, e.what())};
}

void NetworkAccess::add(Network& n, std::unique_ptr<JobBase> job) {
  const fetch::JobId id = job->id();
  n.jobs_.emplace(id, std::move(job));
}

void NetworkAccess::retire(Network& n, fetch::JobId job) {
  auto node = n.jobs_.extract(job);
  n.dispatch(n.gate_.abort_job(job, n.now()));
  n.maybe_rebuild_gate();
  n.arm_wake();
  if (node) {
    // Deleted when the loop next runs: the job is still on the stack.
    node.mapped().release()->deleteLater();
  }
}

void NetworkAccess::enqueue(Network& n, fetch::Ticket ticket) {
  n.dispatch(n.gate_.enqueue(ticket, n.now()));
  n.arm_wake();
}

void NetworkAccess::release(Network& n, fetch::JobId job,
                            fetch::ExchangeId id) {
  n.dispatch(n.gate_.release(job, id, n.now()));
  n.maybe_rebuild_gate();
  n.arm_wake();
}

void NetworkAccess::cool_down(Network& n, fetch::Origin origin,
                              std::chrono::milliseconds pause) {
  n.dispatch(n.gate_.cool_down(origin, pause, n.now()));
  n.arm_wake();
}

HttpRequest NetworkAccess::request(const Network& n,
                                   const fetch::WireRequest& wire,
                                   fetch::Origin origin) {
  HttpRequest r{.url = to_qurl(wire.target),
                .origin = origin,
                .user_agent = n.options_.user_agent.toUtf8()};
  // The key goes to the USGS origin and nowhere else (Bd SF10).
  if (origin == fetch::Origin::usgs and n.key_) {
    const std::string_view key = n.key_->reveal();
    r.api_key = QByteArray{key.data(), static_cast<qsizetype>(key.size())};
  }
  if (wire.if_none_match) {
    r.if_none_match = QByteArray::fromStdString(*wire.if_none_match);
  }
  return r;
}

Exchange NetworkAccess::start(Network& n, HttpRequest request,
                              QObject* receiver, Transport::Done done) {
  return n.transport_->start(std::move(request), receiver, std::move(done));
}

}  // namespace detail

// ---- the network
// --------------------------------------------------------------

Network::Network(NetworkOptions options, std::unique_ptr<Transport> transport,
                 QObject* parent)
    : QObject{parent},
      options_{std::move(options)},
      transport_{std::move(transport)},
      gate_{fetch::KeyPresence::none},
      cache_{std::make_unique<detail::ResultCache>(options_.cache_bytes,
                                                   options_.cache_entries)},
      jitter_{std::random_device{}()} {
  wake_.setSingleShot(true);
  QObject::connect(&wake_, &QTimer::timeout, this, [this] {
    dispatch(gate_.tick(now()));
    arm_wake();
  });
}

Network::~Network() {
  // Jobs first: each aborts its exchanges (through the transport, still
  // alive) and cancels its promise.
  for (auto& entry : jobs_) {
    entry.second->shut_down();
  }
  jobs_.clear();
}

void Network::set_usgs_key(std::optional<ApiKey> key) {
  const bool changed = presence(key) != presence(key_);
  key_ = std::move(key);
  if (changed) {
    pending_presence_ = presence(key_);
    maybe_rebuild_gate();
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

void Network::arm_wake() {
  const auto wake = gate_.next_wake();
  if (not wake) {
    wake_.stop();
    return;
  }
  const auto delay = std::max(std::chrono::milliseconds{0}, *wake - now());
  wake_.start(delay);
}

void Network::maybe_rebuild_gate() {
  if (not pending_presence_) {
    return;
  }
  const bool idle = std::ranges::all_of(fetch::every_origin, [&](auto o) {
    return gate_.in_flight(o) == 0 and gate_.queued(o) == 0;
  });
  if (idle) {
    gate_ = fetch::OriginGate{*pending_presence_};
    pending_presence_.reset();
  }
}

core::Time Network::now() const {
  if (options_.clock_start) {
    return *options_.clock_start +
           std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() - created_);
  }
  return std::chrono::time_point_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now());
}

}  // namespace mov::providers
