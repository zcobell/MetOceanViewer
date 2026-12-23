// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the providers' Qt tests share: a Network over a FakeTransport, the
// fetch driver (mov::test::drive, then the check that no job is left), and
// times and ids.

#include <QFuture>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/type_list.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/providers/cassette.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"

namespace mov::test::providers {

using mov::providers::Network;
using mov::providers::NetworkOptions;

using namespace std::chrono_literals;

/// A Network over a FakeTransport, the transport (owned by the Network:
/// valid while it lives, for FakeTransport::complete) and its log.
struct FakeNetwork {
  std::unique_ptr<Network> network;
  FakeTransport* transport;
  std::shared_ptr<FakeLog> log;
};

[[nodiscard]] inline FakeNetwork fake_network(FakeTransport::Script script,
                                              NetworkOptions options = {}) {
  auto transport = std::make_unique<FakeTransport>(std::move(script));
  FakeNetwork out{.network = nullptr,
                  .transport = transport.get(),
                  .log = transport->log()};
  out.network =
      std::make_unique<Network>(std::move(options), std::move(transport));
  return out;
}

/// One of each data provider (mov::providers::DataProviders) on one
/// Network, and the references a fetch takes to them: the rigs' one place
/// that knows the providers.
class DataProviderSet {
 public:
  explicit DataProviderSet(Network& network)
      : providers_{[&network]<class... P>(core::TypeList<P...> /*list*/) {
          return std::tuple<P...>{P{network}...};
        }(mov::providers::DataProviders{})} {}

  [[nodiscard]] mov::providers::DataProviderRefs refs() noexcept {
    return std::apply(
        [](auto&... provider) {
          return mov::providers::DataProviderRefs{provider...};
        },
        providers_);
  }

 private:
  core::apply_types<mov::providers::DataProviders, std::tuple> providers_;
};

/// Drives a future to its end and checks that no job is left.
template <class T>
[[nodiscard]] std::expected<T, mov::test::DriveError> finish(
    QFuture<T> future, std::chrono::milliseconds timeout = 60s) {
  auto r = mov::test::drive(std::move(future), timeout);
  CHECK(Network::live_jobs() == 0);
  return r;
}

/// Drives a fetch to its end and checks that its job is gone. A fetch
/// that finished cancelled is DriveError::canceled.
template <class T>
[[nodiscard]] std::expected<T, mov::test::DriveError> finish(
    mov::providers::Head<T> head, std::chrono::milliseconds timeout = 60s) {
  return finish(mov::providers::detail::HeadAccess::future(std::move(head)),
                timeout);
}

/// The future behind a Head, for the tests that pin how Qt and a job treat
/// a future held raw (§1.5, §6.4); an owner keeps a Head instead.
template <class T>
[[nodiscard]] QFuture<T> raw(mov::providers::Head<T> head) {
  return mov::providers::detail::HeadAccess::future(std::move(head));
}

/// The UTC instant of a civil date and a time of day.
[[nodiscard]] inline core::Time at(std::chrono::year_month_day day,
                                   std::chrono::milliseconds time_of_day = {}) {
  return core::Time{std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::sys_days{day}.time_since_epoch()) +
                    time_of_day};
}

[[nodiscard]] inline core::TimeRange span(core::Time a, core::Time b) {
  auto r = core::TimeRange::make(a, b);
  REQUIRE(r);
  return *r;
}

template <class P>
[[nodiscard]] core::StationId<P> station(std::string_view id) {
  auto s = core::StationId<P>::make(id);
  REQUIRE(s);
  return *s;
}

/// Checks that a cassette answered every request and was used up.
inline void check_used_up(const Cassette& cassette) {
  for (const QString& url : cassette.unmatched()) {
    FAIL_CHECK("request not in the cassette: " << url.toStdString());
  }
  CHECK(cassette.unused() == 0);
}

}  // namespace mov::test::providers
