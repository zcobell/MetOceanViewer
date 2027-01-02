// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The admission gate (docs/providers-design.md §5.3): per-host limits,
// spacing, cool-downs, withdrawal, turns across jobs, and background work
// that still progresses behind interactive work.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string_view>
#include <vector>

#include "gate_driver.hpp"
#include "mov/fetch/gate.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/test/must.hpp"

namespace {

using namespace mov::fetch;
using std::chrono::milliseconds;

const mov::core::Time t0{
    std::chrono::sys_days{std::chrono::year{2026} / std::chrono::October / 1}};

Ticket ticket(std::uint32_t job, std::uint32_t id, Origin origin,
              Priority priority = Priority::interactive) {
  return {.job = JobId{.value = job},
          .exchange = ExchangeId{.value = id},
          .origin = origin,
          .priority = priority};
}

Admit admit(std::uint32_t job, std::uint32_t id) {
  return {.job = JobId{.value = job}, .exchange = ExchangeId{.value = id}};
}

}  // namespace

TEST_CASE("a host admits up to max_in_flight, then on release",
          "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  CHECK(gate.enqueue(ticket(0, 1, Origin::usgs), t0) ==
        std::vector<Admit>{admit(0, 1)});
  CHECK(gate.enqueue(ticket(0, 2, Origin::usgs), t0) ==
        std::vector<Admit>{admit(0, 2)});
  CHECK(gate.enqueue(ticket(0, 3, Origin::usgs), t0).empty());  // 2 in flight
  CHECK(gate.queued(host_of(Origin::usgs)) == 1);
  CHECK_FALSE(gate.next_wake());  // waits for a release, not the clock
  CHECK(gate.release(JobId{.value = 0}, ExchangeId{.value = 1}, t0) ==
        std::vector<Admit>{admit(0, 3)});
  CHECK(gate.in_flight(host_of(Origin::usgs)) == 2);
}

TEST_CASE("starts are spaced and the gate says when to tick", "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  CHECK(gate.enqueue(ticket(0, 1, Origin::ndbc), t0).size() == 1);
  CHECK(gate.release(JobId{.value = 0}, ExchangeId{.value = 1}, t0).empty());
  CHECK(gate.enqueue(ticket(0, 2, Origin::ndbc), t0).empty());  // 250 ms apart
  CHECK(gate.next_wake() == t0 + milliseconds{250});
  CHECK(gate.tick(t0 + milliseconds{249}).empty());
  CHECK(gate.tick(t0 + milliseconds{250}) == std::vector<Admit>{admit(0, 2)});
}

TEST_CASE("a cool-down holds queued tickets", "[fetch][gate]") {
  OriginGate gate{KeyPresence::present};
  CHECK(gate.cool_down(Origin::usgs, milliseconds{5000}, PauseFrom::us, t0)
            .empty());
  CHECK(gate.enqueue(ticket(0, 1, Origin::usgs), t0).empty());
  CHECK(gate.next_wake() == t0 + milliseconds{5000});
  // A shorter cool-down does not shorten it.
  CHECK(gate.cool_down(Origin::usgs, milliseconds{10}, PauseFrom::us, t0)
            .empty());
  CHECK(gate.tick(t0 + milliseconds{5000}) == std::vector<Admit>{admit(0, 1)});
}

TEST_CASE("a withdrawn or aborted ticket is never admitted", "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  CHECK(gate.enqueue(ticket(0, 1, Origin::github), t0).size() == 1);
  CHECK(gate.enqueue(ticket(0, 2, Origin::github), t0).empty());
  CHECK(gate.enqueue(ticket(1, 3, Origin::github), t0).empty());
  CHECK(gate.release(JobId{.value = 0}, ExchangeId{.value = 2}, t0).empty());
  // Job 0 is aborted: its ticket in flight frees the origin for job 1.
  CHECK(gate.abort_job(JobId{.value = 0}, t0) ==
        std::vector<Admit>{admit(1, 3)});
}

TEST_CASE("jobs take turns within a class", "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  // github admits one at a time.
  CHECK(gate.enqueue(ticket(0, 1, Origin::github), t0).size() == 1);
  CHECK(gate.enqueue(ticket(0, 2, Origin::github), t0).empty());
  CHECK(gate.enqueue(ticket(0, 3, Origin::github), t0).empty());
  CHECK(gate.enqueue(ticket(1, 4, Origin::github), t0).empty());
  std::vector<Admit> order;
  ExchangeId current{.value = 1};
  JobId current_job{.value = 0};
  for (int i = 0; i < 3; ++i) {
    const auto next = gate.release(current_job, current, t0);
    REQUIRE(next.size() == 1);
    order.push_back(next[0]);
    current = next[0].exchange;
    current_job = next[0].job;
  }
  CHECK(order == std::vector<Admit>{admit(0, 2), admit(1, 4), admit(0, 3)});
}

TEST_CASE("interactive goes first, background still progresses",
          "[fetch][gate]") {
  OriginGate gate{KeyPresence::none, 2};
  CHECK(gate.enqueue(ticket(0, 1, Origin::github), t0).size() == 1);
  CHECK(gate.enqueue(ticket(9, 100, Origin::github, Priority::background), t0)
            .empty());
  for (std::uint32_t i = 2; i < 6; ++i) {
    CHECK(gate.enqueue(ticket(0, i, Origin::github), t0).empty());
  }
  std::vector<Admit> order;
  Admit current = admit(0, 1);
  for (int i = 0; i < 5; ++i) {
    const auto next = gate.release(current.job, current.exchange, t0);
    REQUIRE(next.size() == 1);
    order.push_back(next[0]);
    current = next[0];
  }
  CHECK(order == std::vector<Admit>{admit(0, 2), admit(0, 3), admit(9, 100),
                                    admit(0, 4), admit(0, 5)});
}

TEST_CASE("a secondary ticket goes after interactive and before background",
          "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  CHECK(gate.enqueue(ticket(0, 1, Origin::github), t0).size() == 1);
  CHECK(gate.enqueue(ticket(9, 2, Origin::github, Priority::background), t0)
            .empty());
  CHECK(gate.enqueue(ticket(5, 3, Origin::github, Priority::secondary), t0)
            .empty());
  CHECK(gate.enqueue(ticket(0, 4, Origin::github), t0).empty());
  CHECK(gate.release(JobId{.value = 0}, ExchangeId{.value = 1}, t0) ==
        std::vector<Admit>{admit(0, 4)});
  CHECK(gate.release(JobId{.value = 0}, ExchangeId{.value = 4}, t0) ==
        std::vector<Admit>{admit(5, 3)});
  CHECK(gate.release(JobId{.value = 5}, ExchangeId{.value = 3}, t0) ==
        std::vector<Admit>{admit(9, 2)});
}

TEST_CASE("no class starves behind interactive work without an end",
          "[fetch][gate]") {
  OriginGate gate{KeyPresence::none, 2};
  CHECK(gate.enqueue(ticket(0, 1, Origin::github), t0).size() == 1);
  for (std::uint32_t i = 0; i < 2; ++i) {
    CHECK(
        gate.enqueue(ticket(5, 50 + i, Origin::github, Priority::secondary), t0)
            .empty());
    CHECK(gate.enqueue(ticket(9, 90 + i, Origin::github, Priority::background),
                       t0)
              .empty());
  }
  for (std::uint32_t i = 2; i < 6; ++i) {
    CHECK(gate.enqueue(ticket(0, i, Origin::github), t0).empty());
  }
  std::vector<Admit> order;
  Admit current = admit(0, 1);
  for (int i = 0; i < 8; ++i) {
    const auto next = gate.release(current.job, current.exchange, t0);
    REQUIRE(next.size() == 1);
    order.push_back(next[0]);
    current = next[0];
  }
  CHECK(order == std::vector<Admit>{admit(0, 2), admit(0, 3), admit(5, 50),
                                    admit(9, 90), admit(0, 4), admit(0, 5),
                                    admit(5, 51), admit(9, 91)});
}

TEST_CASE("a host is held only while its server asked for quiet",
          "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  CHECK(gate.held_for(host_of(Origin::coops_data)) == milliseconds{0});
  CHECK(
      gate.cool_down(Origin::coops_data, milliseconds{9000}, PauseFrom::us, t0)
          .empty());
  CHECK(gate.held_for(host_of(Origin::coops_data)) == milliseconds{0});
  CHECK(gate.cool_down(Origin::coops_metadata, milliseconds{5000},
                       PauseFrom::server, t0)
            .empty());
  CHECK(gate.held_for(host_of(Origin::coops_data)) == milliseconds{5000});
  CHECK(gate.held_for(host_of(Origin::usgs)) == milliseconds{0});
  // A shorter one does not end the longer one.
  CHECK(gate.cool_down(Origin::coops_data, milliseconds{1000},
                       PauseFrom::server, t0)
            .empty());
  CHECK(gate.tick(t0 + milliseconds{4999}).empty());
  CHECK(gate.held_for(host_of(Origin::coops_data)) == milliseconds{1});
  CHECK(gate.tick(t0 + milliseconds{5000}).empty());
  // Our own pause goes on.
  CHECK(gate.held_for(host_of(Origin::coops_data)) == milliseconds{0});
}

// The fetch that was refused reports the server's own number; the host is
// asked again after an hour, whatever that number is.
TEST_CASE("no answer closes a host for more than an hour",
          "[fetch][gate][regression]") {
  using mov::fetch::longest_host_pause;
  STATIC_REQUIRE(longest_host_pause == std::chrono::hours{1});
  struct Header {
    std::string_view retry_after;
    std::optional<std::string_view> date;
  };
  const auto asked =
      GENERATE(Header{.retry_after = "2147483648", .date = {}},
               Header{.retry_after = "99999999999999999999", .date = {}},
               Header{.retry_after = "1798761600", .date = {}},  // a Unix time
               Header{.retry_after = "86400", .date = {}},
               Header{.retry_after = "Fri, 15 Oct 2027 12:00:00 GMT",
                      .date = "Thu, 15 Oct 2026 12:00:00 GMT"});
  CAPTURE(asked.retry_after);
  const std::chrono::seconds pause =
      mov::test::must(mov::fetch::retry_after(asked.retry_after, asked.date));
  REQUIRE(pause >= std::chrono::hours{24});
  OriginGate gate{KeyPresence::none};
  CHECK(gate.cool_down(Origin::ndbc, pause, PauseFrom::server, t0).empty());
  CHECK(gate.held_for(host_of(Origin::ndbc)) == longest_host_pause);
  CHECK(gate.enqueue(ticket(1, 1, Origin::ndbc), t0).empty());
  CHECK(gate.next_wake() == t0 + longest_host_pause);
  CHECK(gate.tick(t0 + longest_host_pause - milliseconds{1}).empty());
  CHECK(gate.tick(t0 + longest_host_pause) == std::vector<Admit>{admit(1, 1)});
  CHECK(gate.held_for(host_of(Origin::ndbc)) == milliseconds{0});
  // The server still means it.
  CHECK(gate.cool_down(Origin::ndbc, pause, PauseFrom::server,
                       t0 + longest_host_pause)
            .empty());
  CHECK(gate.held_for(host_of(Origin::ndbc)) == longest_host_pause);
}

TEST_CASE("a class that left the gate leaves no turn behind",
          "[fetch][gate][regression]") {
  // Bryce M1: a secondary ticket is passed over until its class is due, and
  // withdrawn. A new one is no more due than any other that has just come.
  OriginGate gate{KeyPresence::none, 2};
  REQUIRE(gate.enqueue(ticket(0, 1, Origin::github), t0).size() == 1);
  for (std::uint32_t id = 2; id <= 4; ++id) {
    CHECK(gate.enqueue(ticket(0, id, Origin::github), t0).empty());
  }
  CHECK(gate.enqueue(ticket(1, 50, Origin::github, Priority::secondary), t0)
            .empty());
  CHECK(gate.release(JobId{.value = 0}, ExchangeId{.value = 1}, t0) ==
        std::vector<Admit>{admit(0, 2)});
  CHECK(gate.release(JobId{.value = 0}, ExchangeId{.value = 2}, t0) ==
        std::vector<Admit>{admit(0, 3)});
  SECTION("by its ticket") {
    CHECK(gate.release(JobId{.value = 1}, ExchangeId{.value = 50}, t0).empty());
  }
  SECTION("with its job") {
    CHECK(gate.abort_job(JobId{.value = 1}, t0).empty());
  }
  CHECK(gate.enqueue(ticket(2, 60, Origin::github, Priority::secondary), t0)
            .empty());
  CHECK(gate.release(JobId{.value = 0}, ExchangeId{.value = 3}, t0) ==
        std::vector<Admit>{admit(0, 4)});
  CHECK(gate.release(JobId{.value = 0}, ExchangeId{.value = 4}, t0) ==
        std::vector<Admit>{admit(2, 60)});
}

TEST_CASE("the two CO-OPS origins share one host's places", "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  // Two places for both APIs: a third ticket waits, whichever API it is for.
  CHECK(gate.enqueue(ticket(0, 1, Origin::coops_data), t0).size() == 1);
  CHECK(
      gate.enqueue(ticket(1, 2, Origin::coops_metadata), t0 + milliseconds{200})
          .size() == 1);
  CHECK(
      gate.enqueue(ticket(1, 3, Origin::coops_metadata), t0 + milliseconds{400})
          .empty());
  CHECK(gate.in_flight(host_of(Origin::coops_data)) == 2);
  CHECK(gate.queued(host_of(Origin::coops_data)) == 1);
}

TEST_CASE("CO-OPS starts are spaced across its two origins", "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  CHECK(gate.enqueue(ticket(0, 1, Origin::coops_metadata), t0).size() == 1);
  CHECK(gate.enqueue(ticket(1, 2, Origin::coops_data), t0).empty());
  CHECK(gate.next_wake() == t0 + milliseconds{200});
  CHECK(gate.tick(t0 + milliseconds{200}) == std::vector<Admit>{admit(1, 2)});
}

TEST_CASE("interactive CO-OPS data goes ahead of a background catalog build",
          "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  CHECK(gate.enqueue(ticket(9, 1, Origin::coops_metadata, Priority::background),
                     t0)
            .size() == 1);
  CHECK(gate.enqueue(ticket(9, 2, Origin::coops_metadata, Priority::background),
                     t0)
            .empty());  // spacing
  CHECK(gate.enqueue(ticket(0, 3, Origin::coops_data), t0).empty());
  CHECK(gate.tick(t0 + milliseconds{200}) == std::vector<Admit>{admit(0, 3)});
}

TEST_CASE("a 429 from either CO-OPS API pauses both", "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  CHECK(gate.cool_down(Origin::coops_metadata, milliseconds{5000},
                       PauseFrom::us, t0)
            .empty());
  CHECK(gate.enqueue(ticket(0, 1, Origin::coops_data), t0).empty());
  CHECK(gate.next_wake() == t0 + milliseconds{5000});
  CHECK(gate.tick(t0 + milliseconds{5000}) == std::vector<Admit>{admit(0, 1)});
  CHECK(gate.cool_down(Origin::coops_data, milliseconds{1000}, PauseFrom::us,
                       t0 + milliseconds{5000})
            .empty());
  CHECK(gate.enqueue(ticket(1, 2, Origin::coops_metadata),
                     t0 + milliseconds{5000})
            .empty());
  CHECK(gate.next_wake() == t0 + milliseconds{6000});
}

TEST_CASE("a feed back in time is taken as the latest seen", "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  CHECK(gate.enqueue(ticket(0, 1, Origin::ndbc), t0 + milliseconds{1000})
            .size() == 1);
  CHECK(gate.release(JobId{.value = 0}, ExchangeId{.value = 1}, t0).empty());
  CHECK(gate.enqueue(ticket(0, 2, Origin::ndbc), t0).empty());
  CHECK(gate.next_wake() == t0 + milliseconds{1250});
}

TEST_CASE("the gate's laws hold over 2000 generated scripts",
          "[fetch][gate][property]") {
  std::seed_seq seed{2026U, 10U, 15U, 7U};
  std::mt19937_64 rng{seed};
  std::uniform_int_distribution<std::size_t> length{1, 200};
  std::uniform_int_distribution<int> byte{0, 255};
  std::size_t admitted = 0;
  for (int i = 0; i < 2000; ++i) {
    std::vector<std::uint8_t> script(length(rng));
    for (auto& b : script) {
      b = static_cast<std::uint8_t>(byte(rng));
    }
    const auto d = mov::fetch::test::run_gate_script(script);
    INFO("script " << i << ": " << d.violation());
    REQUIRE(d.ok());
    admitted += d.admitted();
  }
  CHECK(admitted > 0);
}

TEST_CASE("a key changes the USGS limit and keeps queues and cool-downs",
          "[fetch][gate]") {
  OriginGate gate{KeyPresence::none};
  for (std::uint32_t i = 1; i <= 4; ++i) {
    static_cast<void>(gate.enqueue(ticket(1, i, Origin::usgs), t0));
  }
  CHECK(gate.in_flight(host_of(Origin::usgs)) == 2);
  CHECK(gate.queued(host_of(Origin::usgs)) == 2);
  // A key admits two more at once: the queue is kept, not rebuilt.
  CHECK(gate.set_key(KeyPresence::present, t0) ==
        std::vector<Admit>{admit(1, 3), admit(1, 4)});
  // A cool-down survives a change back.
  static_cast<void>(
      gate.cool_down(Origin::usgs, milliseconds{1000}, PauseFrom::us, t0));
  static_cast<void>(gate.enqueue(ticket(1, 5, Origin::usgs), t0));
  CHECK(gate.set_key(KeyPresence::none, t0).empty());
  CHECK(gate.release(JobId{.value = 1}, ExchangeId{.value = 1}, t0).empty());
  CHECK(gate.queued(host_of(Origin::usgs)) == 1);
}
