// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The job that compares all stations of a run (mov/app/all_stations_job.hpp)
// by itself: what it asks, and when.

#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <functional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "all_stations_rig.hpp"
#include "mov/app/all_stations_job.hpp"
#include "mov/app/all_stations_plan.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/estimate.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace {

namespace app = mov::app;
using app::AllStationsJob;
using mov::test::must;
using mov::test::app::AllStationsRig;
using mov::test::app::asks_gauge;
using mov::test::app::at_gauge;
using mov::test::app::five_days;
using mov::test::app::storm_asked_for;
using mov::test::app::test_now;
using mov::test::providers::FakeAnswer;
using mov::test::providers::FakeResponse;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using Scope = AllStationsJob::Scope;
using namespace std::chrono_literals;

[[nodiscard]] FakeResponse hanging(const HttpRequest& /*request*/) {
  return {.what = FakeAnswer{}, .when = Hang{}};
}

struct Rig : AllStationsRig {
  using AllStationsRig::AllStationsRig;

  [[nodiscard]] app::AllStationsAsked asked(app::TimeToCompare over = {}) {
    return {.inputs = pairs.inputs(),
            .run = coast,
            .time = over,
            .now = test_now()};
  }
  /// Shows the plan of now. Whether it is another.
  bool show(app::TimeToCompare over = {}) {
    auto of = asked(over);
    auto plan = must(app::all_stations_plan(of));
    return job.show(std::move(of), std::move(plan));
  }
  void finish() {
    REQUIRE(until([this] { return not job.running(); }));
  }
  [[nodiscard]] std::size_t requests(Scope scope) const {
    return mov::fetch::requests_in(job.requests(scope));
  }
  [[nodiscard]] std::ptrdiff_t asked_so_far() const {
    return mov::test::app::sent_with(fake, QStringLiteral("water_level"));
  }

  AllStationsJob job{{.layers = projects,
                      .saved = saved,
                      .providers = providers.refs(),
                      .clock = time,
                      .timers = time}};
};

template <class T>
[[nodiscard]] bool is(const app::StationResult& result) {
  return std::holds_alternative<T>(result.outcome);
}

}  // namespace

TEST_CASE("while another plan is made no gauge is asked",
          "[app][all_stations]") {
  Rig rig{{at_gauge(0), at_gauge(1), at_gauge(2), at_gauge(3), at_gauge(4),
           at_gauge(5), at_gauge(6), at_gauge(7)},
          8,
          hanging};
  static_cast<void>(rig.show());
  rig.job.start(Scope::due);
  // CO-OPS is asked two at once: the other lanes wait for it.
  REQUIRE(rig.until([&rig] { return rig.fake.transport->hanging() == 2; }));
  rig.job.hold();
  const auto answer_all = [&rig] {
    return rig.until([&rig] {
      static_cast<void>(rig.fake.transport->complete_all(storm_asked_for));
      return rig.asked_so_far() >= 6 and rig.fake.transport->hanging() == 0;
    });
  };
  REQUIRE(answer_all());
  rig.take_turns(20);
  CHECK(rig.asked_so_far() == 6);
  CHECK(rig.job.running());
  CHECK(rig.job.done() == 0);

  SECTION("which comes to nothing") {
    rig.job.go_on();
    CHECK(rig.job.running());
  }
  SECTION("which is the same") { CHECK_FALSE(rig.show()); }
  REQUIRE(rig.until([&rig] {
    static_cast<void>(rig.fake.transport->complete_all(storm_asked_for));
    return not rig.job.running();
  }));
  CHECK(rig.asked_so_far() == 8);
  CHECK(rig.job.done() == 8);
}

TEST_CASE("a pause that one network asks for holds up no other",
          "[app][all_stations]") {
  // More stations at CO-OPS than there are lanes, and the last one at a gauge
  // that is here.
  auto places = mov::core::to_vector(
      std::views::iota(std::size_t{0}, AllStationsJob::lanes + 1) |
      std::views::transform([](std::size_t i) { return at_gauge(i); }));
  places.push_back({.name = "Inland", .lat = 31.0});
  Rig rig{places, places.size() - 1, [](const HttpRequest& /*request*/) {
            return FakeResponse{
                .what = FakeAnswer{.status = 429, .retry_after = "60"}};
          }};
  mov::test::app::add_table(
      rig.projects, mov::test::app::run_at({{.name = "Logger", .lat = 31.0}}),
      QStringLiteral("My gauges"));
  static_cast<void>(rig.show());
  REQUIRE(rig.job.outcomes().size() == places.size());
  rig.job.start(Scope::due);
  CHECK(rig.until_told(
      [&rig] { return app::has_numbers(rig.job.outcomes().back().outcome); }));
  CHECK(rig.job.running());
  CHECK(rig.job.done() == 1);
}

TEST_CASE("a part of what is asked for is not asked beside it",
          "[app][all_stations]") {
  // Two stations at gauge 0, the second with the first two days only.
  Rig rig{{at_gauge(0), {.name = "Short", .lat = 29.0002, .hours = 49}},
          1,
          [](const HttpRequest& r) {
            FakeResponse response = storm_asked_for(r);
            response.when = 400ms;
            return response;
          }};
  static_cast<void>(rig.show());
  REQUIRE(rig.job.plan()->tasks.size() == 2);
  rig.job.start(Scope::due);
  rig.finish();
  CHECK(rig.asked_so_far() == 1);
  CHECK(std::ranges::all_of(rig.job.outcomes(), app::has_numbers,
                            &app::StationResult::outcome));
}

TEST_CASE("the answers of gauges that are compared no more are not kept",
          "[app][all_stations]") {
  Rig rig{{at_gauge(0)}, 1};
  static_cast<void>(rig.show());
  rig.job.start(Scope::due);
  rig.finish();
  rig.pairs.set_tolerance(must(mov::view::PairingTolerance::make(1)));
  CHECK(rig.show());
  CHECK(rig.job.outcomes().empty());
  rig.pairs.set_tolerance(must(mov::view::PairingTolerance::make(1'000)));
  CHECK(rig.show());
  CHECK(rig.requests(Scope::due) == 1);
}

TEST_CASE("what failed is due, and what has no data is not",
          "[app][all_stations]") {
  bool refuses = true;
  Rig rig{{at_gauge(0), at_gauge(1), at_gauge(2)},
          3,
          [&refuses](const HttpRequest& r) {
            if (asks_gauge(r, 0) and refuses) {
              return mov::test::app::refusal();
            }
            return asks_gauge(r, 1) ? mov::test::app::no_data()
                                    : storm_asked_for(r);
          }};
  static_cast<void>(rig.show());
  CHECK(rig.job.due().stations == 3);
  CHECK(rig.requests(Scope::due) == 3);
  rig.job.start(Scope::due);
  rig.finish();
  CHECK(is<app::Unanswered>(rig.job.outcomes()[0]));
  CHECK(is<app::GaugeHasNone>(rig.job.outcomes()[1]));
  CHECK(app::has_numbers(rig.job.outcomes()[2].outcome));
  CHECK(rig.job.due().stations == 1);
  CHECK(rig.job.due().failed == 1);
  CHECK(rig.requests(Scope::due) == 1);

  refuses = false;
  rig.job.start(Scope::due);
  rig.finish();
  CHECK(rig.asked_so_far() == 4);
  CHECK(app::has_numbers(rig.job.outcomes()[0].outcome));
  CHECK(rig.job.due().stations == 0);

  SECTION("then there is nothing to start") {
    rig.job.start(Scope::due);
    CHECK_FALSE(rig.job.running());
  }
  SECTION("unless the gauges are asked anew") {
    // Not the one that is known to have none: the plan says so still.
    CHECK(rig.requests(Scope::anew) == 2);
    rig.job.start(Scope::anew);
    CHECK(rig.job.total() == 2);
    rig.finish();
    CHECK(rig.asked_so_far() == 6);
    CHECK(rig.job.due().stations == 0);
  }
  SECTION("in a time that the run does not have each says so") {
    const auto after = five_days().end() + 24h;
    CHECK_FALSE(rig.show({.from = after, .to = after + 24h}));
    CHECK(rig.job.due().stations == 3);
    rig.job.start(Scope::due);
    rig.finish();
    CHECK(is<app::NothingModeled>(rig.job.outcomes()[0]));
    CHECK(rig.job.due().stations == 0);
    CHECK_FALSE(rig.show());
    CHECK(rig.job.due().stations == 3);
  }
}
