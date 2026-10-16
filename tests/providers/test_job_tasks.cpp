// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A job's pool tasks (docs/providers-design.md §6.3, §10.2, Bryce 6a/6b):
// a parse or a merge in flight stops when the fetch is cancelled, and a
// Network destroyed with a parse in flight leaves the task to end on its
// own, its continuation dropped. The spec's parse and merge spin until the
// test lets them go or their StopToken asks them to stop; they record
// which it was.

#include <QFuture>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <thread>
#include <utility>
#include <vector>

#include "fake_transport.hpp"
#include "mov/core/cancelled.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/wire/github.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/providers/detail/job.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/qt_drive.hpp"
#include "provider_test_support.hpp"

namespace {

namespace fetch = mov::fetch;
using namespace mov::providers;
using namespace mov::providers::test;

/// What a spinning task saw. Shared with the pool: atomics only.
struct Gate {
  std::atomic<bool> entered{false};
  std::atomic<bool> release{false};
  std::atomic<bool> stopped{false};
  std::atomic<bool> left{false};
};

Gate parse_gate;
Gate merge_gate;

void reset(Gate& g) {
  g.entered = false;
  g.release = false;
  g.stopped = false;
  g.left = false;
}

/// Spins until released or asked to stop; true when stopped.
bool spin(Gate& g, const mov::core::StopToken& stop) {
  g.entered = true;
  while (not g.release.load()) {
    if (stop.stop_requested()) {
      g.stopped = true;
      g.left = true;
      return true;
    }
    std::this_thread::yield();
  }
  g.left = true;
  return false;
}

struct SpinRequest {
  friend bool operator==(SpinRequest, SpinRequest) = default;
};
struct SpinUnit {
  friend bool operator==(SpinUnit, SpinUnit) = default;
};
struct SpinTarget {
  friend bool operator==(SpinTarget, SpinTarget) = default;
};

/// One unit of one exchange (GitHub's latest release URL, never sent: the
/// FakeTransport answers).
struct SpinSpec {
  using Request = SpinRequest;
  using Unit = SpinUnit;
  using Target = SpinTarget;
  using Parsed = int;
  using Part = int;
  using Value = int;

  static std::expected<std::vector<Unit>, fetch::Error> initial(
      const Request& /*r*/, mov::core::Time /*now*/) {
    return std::vector<Unit>{Unit{}};
  }
  static std::vector<Target> targets(const Request& /*r*/, const Unit& /*u*/) {
    return {Target{}};
  }
  static fetch::WireRequest wire(const Target& /*t*/) {
    return {.target = mov::io::wire::github::latest_release_target(),
            .if_none_match = std::nullopt};
  }
  static fetch::Origin origin(const Target& t) {
    return mov::io::wire::origin_of(wire(t).target);
  }
  static fetch::UnitLabel label(const Request& /*r*/, const Unit& /*u*/) {
    return fetch::LatestRelease{};
  }
  static std::expected<std::vector<Unit>, fetch::Error> next(
      const Request& /*r*/, const Unit& /*u*/,
      const fetch::UnitOutcome<Parsed>& /*outcome*/) {
    return std::vector<Unit>{};
  }
  static fetch::ParseResult<Parsed> parse(const Target& /*t*/,
                                          const fetch::Body& /*body*/,
                                          const mov::io::ReadContext& ctx) {
    if (spin(parse_gate, ctx.stop)) {
      return std::unexpected{fetch::Error{mov::core::Cancelled{}}};
    }
    return mov::io::Read<fetch::SlotResult<Parsed>>{.value = 1, .warnings = {}};
  }
  static Part into_part(fetch::Received<Parsed> received) {
    return std::move(received).into_first();
  }
  static bool has_data(const Part& /*p*/) { return true; }
  static std::expected<mov::io::Read<Value>, fetch::Error> merge(
      const Request& /*r*/, const std::vector<Part>& parts,
      const mov::core::StopToken& stop) {
    if (spin(merge_gate, stop)) {
      return std::unexpected{fetch::Error{mov::core::Cancelled{}}};
    }
    return mov::io::Read<Value>{.value = static_cast<int>(parts.size()),
                                .warnings = {}};
  }
};

static_assert(fetch::WireSpec<SpinSpec>);
using Plan = fetch::OneStage<SpinSpec>;

QFuture<Result<int>> start(Network& network) {
  return detail::start_job<Plan, int>(network, SpinRequest{}, FetchOptions{},
                                      [](int v) { return v; });
}

FakeNetwork answering() {
  return fake_network(
      [](const HttpRequest&) { return FakeResponse{.body = "{}"}; });
}

}  // namespace

TEST_CASE("a cancelled fetch stops its parse", "[providers][job][cancel]") {
  reset(parse_gate);
  reset(merge_gate);
  auto fake = answering();
  QFuture<Result<int>> f = start(*fake.network);
  REQUIRE(
      mov::test::drive_until([] { return parse_gate.entered.load(); }, 30s));
  f.cancelChain();
  CHECK(finish(f) == std::unexpected{mov::test::DriveError::canceled});
  REQUIRE(mov::test::drive_until([] { return parse_gate.left.load(); }, 30s));
  CHECK(parse_gate.stopped);
  CHECK(not merge_gate.entered);
}

TEST_CASE("a cancelled fetch stops its merge", "[providers][job][cancel]") {
  reset(parse_gate);
  reset(merge_gate);
  parse_gate.release = true;
  auto fake = answering();
  QFuture<Result<int>> f = start(*fake.network);
  REQUIRE(
      mov::test::drive_until([] { return merge_gate.entered.load(); }, 30s));
  f.cancelChain();
  CHECK(finish(f) == std::unexpected{mov::test::DriveError::canceled});
  REQUIRE(mov::test::drive_until([] { return merge_gate.left.load(); }, 30s));
  CHECK(merge_gate.stopped);
}

TEST_CASE("a released parse and merge finish the fetch", "[providers][job]") {
  reset(parse_gate);
  reset(merge_gate);
  parse_gate.release = true;
  merge_gate.release = true;
  auto fake = answering();
  const auto r = finish(start(*fake.network));
  REQUIRE(r);
  REQUIRE(*r);
  CHECK((*r)->value == 1);
  CHECK(not parse_gate.stopped);
  CHECK(not merge_gate.stopped);
}

TEST_CASE("a Network destroyed with a parse in flight",
          "[providers][job][cancel]") {
  // Bryce 6b: the job is gone; the parse sees its stop, ends, and its
  // continuation (with the job as context) never runs.
  reset(parse_gate);
  reset(merge_gate);
  auto fake = answering();
  const QFuture<Result<int>> f = start(*fake.network);
  REQUIRE(
      mov::test::drive_until([] { return parse_gate.entered.load(); }, 30s));
  fake.network.reset();
  CHECK(f.isCanceled());
  REQUIRE(mov::test::drive_until([] { return parse_gate.left.load(); }, 30s));
  CHECK(parse_gate.stopped);
  mov::test::flush_deferred_deletes();
  CHECK(Network::live_jobs() == 0);
  CHECK(not merge_gate.entered);
}
