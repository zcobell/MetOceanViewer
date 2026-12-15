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
#include <utility>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/providers/cassette.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"

namespace mov::providers::test {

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

/// Drives a fetch to its end and checks that its job is gone.
template <class T>
[[nodiscard]] std::expected<T, mov::test::DriveError> finish(
    QFuture<T> future, std::chrono::milliseconds timeout = 60s) {
  auto r = mov::test::drive(std::move(future), timeout);
  CHECK(Network::live_jobs() == 0);
  return r;
}

/// The UTC instant of a civil date and time.
[[nodiscard]] inline core::Time at(int y, unsigned mo, unsigned d,
                                   unsigned h = 0, unsigned mi = 0) {
  const std::chrono::sys_days day{std::chrono::year{y} /
                                  std::chrono::month{mo} / std::chrono::day{d}};
  return core::Time{
      std::chrono::duration_cast<std::chrono::milliseconds>(
          day.time_since_epoch()) +
      std::chrono::milliseconds{(h * 3'600'000LL) + (mi * 60'000LL)}};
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

}  // namespace mov::providers::test
