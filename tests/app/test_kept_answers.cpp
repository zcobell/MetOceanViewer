// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The gauges' answers that are kept, and their bound
// (mov/app/kept_answers.hpp).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <utility>
#include <variant>

#include "all_stations_rig.hpp"
#include "mov/app/all_stations_plan.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/kept_answers.hpp"
#include "mov/app/pair_fetch.hpp"
#include "mov/app/pair_question.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "run_pair_support.hpp"

namespace {

namespace app = mov::app;
namespace core = mov::core;
using app::GaugeAnswer;
using app::KeptAnswers;
using app::PairQuestion;
using mov::test::must;
using mov::test::app::AllStationsRig;
using mov::test::app::at_gauge;
using mov::test::app::five_days;
using mov::test::app::test_now;
using namespace std::chrono_literals;

/// Two stations, each at a gauge, and the plan to compare them.
struct Rig : AllStationsRig {
  Rig() : AllStationsRig{{at_gauge(0), at_gauge(1)}, 2} {}

  [[nodiscard]] app::AllStationsPlan plan(app::TimeToCompare over = {},
                                          std::optional<std::size_t> only = {}) {
    app::AllStationsPlan made =
        must(app::all_stations_plan({.inputs = pairs.inputs(),
                                     .run = coast,
                                     .time = over,
                                     .now = test_now()}));
    if (only) {
      made.tasks = {made.tasks[*only]};
    }
    return made;
  }
  /// What is asked of gauge `i`.
  [[nodiscard]] PairQuestion question(std::size_t i) {
    return std::get<PairQuestion>(plan().tasks[i].data);
  }
  /// Its answer to `asked`, from the network.
  [[nodiscard]] GaugeAnswer answer(const PairQuestion& asked) {
    gauge.ask(asked);
    REQUIRE(until([this] {
      return std::holds_alternative<app::PairHere>(gauge.state());
    }));
    return {.question = asked, .arrival = *gauge.arrival()};
  }

  app::PairFetch gauge{providers.refs(), saved, time, time,
                       mov::fetch::Priority::background};
};

/// `question` without its first day.
[[nodiscard]] PairQuestion of_less(PairQuestion question) {
  question.range = mov::test::providers::span(question.range.begin() + 24h,
                                              question.range.end());
  return question;
}

constexpr std::size_t samples_of_five_days = 121;

}  // namespace

TEST_CASE("an answer serves every question that it covers",
          "[app][all_stations]") {
  Rig rig;
  const PairQuestion whole = rig.question(0);
  const PairQuestion less = of_less(whole);
  KeptAnswers kept;
  CHECK(kept.find(whole) == nullptr);
  kept.keep(rig.answer(less));
  CHECK(kept.find(less) != nullptr);
  CHECK(kept.find(whole) == nullptr);
  CHECK(kept.samples() == samples_of_five_days - 24);

  // The longer one takes its place.
  kept.keep(rig.answer(whole));
  CHECK(kept.samples() == samples_of_five_days);
  CHECK(kept.find(less) == kept.find(whole));
  CHECK(kept.find(rig.question(1)) == nullptr);

  // That a gauge has nothing is an answer, too, and takes no room.
  kept.keep({.question = rig.question(1), .arrival = std::nullopt});
  REQUIRE(kept.find(of_less(rig.question(1))) != nullptr);
  CHECK(not kept.find(rig.question(1))->arrival.has_value());
  CHECK(kept.samples() == samples_of_five_days);

  kept.clear();
  CHECK(kept.find(whole) == nullptr);
  CHECK(kept.samples() == 0);
}

TEST_CASE("what there is no room for is not kept", "[app][all_stations]") {
  Rig rig;
  KeptAnswers kept{samples_of_five_days + 1};
  kept.keep(rig.answer(rig.question(0)));
  kept.keep(rig.answer(rig.question(1)));
  CHECK(kept.find(rig.question(0)) != nullptr);
  CHECK(kept.find(rig.question(1)) == nullptr);
  CHECK(kept.samples() == samples_of_five_days);
}

TEST_CASE("only what the plan asks for stays", "[app][all_stations]") {
  Rig rig;
  KeptAnswers kept;
  kept.keep(rig.answer(rig.question(0)));
  kept.keep(rig.answer(rig.question(1)));
  // Another time of the same gauges, and one in which the run has nothing.
  const core::Time start = five_days().begin();
  kept.keep_only_for(rig.plan({.from = start + 48h}));
  kept.keep_only_for(rig.plan({.from = start + 480h}));
  CHECK(kept.samples() == 2 * samples_of_five_days);

  kept.keep_only_for(rig.plan({}, 1));
  CHECK(kept.find(rig.question(0)) == nullptr);
  CHECK(kept.find(rig.question(1)) != nullptr);
  CHECK(kept.samples() == samples_of_five_days);

  // The same gauge on another datum.
  app::AllStationsPlan other =
      must(app::all_stations_plan({.inputs = rig.pairs.inputs(),
                                   .run = rig.coast,
                                   .picked = core::coops::Datum::mllw,
                                   .now = test_now()}));
  kept.keep_only_for(other);
  CHECK(kept.samples() == 0);
}
