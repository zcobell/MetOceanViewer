// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <QObject>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/pair_fetch.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::app::HasNone;
using mov::app::NotAsked;
using mov::app::PairFetch;
using mov::app::PairHere;
using mov::app::PairQuestion;
using mov::test::must;
using mov::test::app::asks_for;
using mov::test::app::Coops;
using mov::test::app::five_days;
using mov::test::app::no_data;
using mov::test::app::refusal;
using mov::test::app::sent_with;
using mov::test::providers::answer;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using namespace std::chrono_literals;

const QString six_minute = QStringLiteral("product=water_level");
const QString hourly = QStringLiteral("product=hourly_height");

/// The gauge beside a run at Pensacola, asked as its pair says.
struct Rig {
  explicit Rig(FakeTransport::Script script)
      : fake{mov::test::providers::fake_network(
            std::move(script), {.clock_start = mov::test::app::test_now()})} {
    layers.install<Coops>(
        mov::test::app::layer_of<Coops>(mov::test::app::coops_stations()));
    mov::test::app::without_other_networks(layers);
  }

  /// What is asked of the gauge over `range`.
  [[nodiscard]] PairQuestion question(
      const core::TimeRange& range = five_days()) const {
    return {.choice = must(view::observed_choice(
                pairs.inputs(), mov::test::app::pensacola(),
                core::QuantityId{core::Quantity::water_level}, range,
                std::nullopt)),
            .wanted = core::Quantity::water_level,
            .range = range};
  }
  [[nodiscard]] bool ended() {
    return mov::test::drive_until([this] { return not fetch->progress(); },
                                  30s);
  }
  [[nodiscard]] bool hanging() {
    return mov::test::drive_until(
        [this] { return fake.transport->hanging() > 0; }, 30s);
  }
  [[nodiscard]] const PairHere& here() const {
    const auto* const shown = std::get_if<PairHere>(&fetch->state());
    REQUIRE(shown != nullptr);
    return *shown;
  }
  template <class State>
  [[nodiscard]] bool is() const {
    return std::holds_alternative<State>(fetch->state());
  }

  mov::test::ManualTime time{mov::test::app::test_now()};
  mov::test::providers::FakeNetwork fake;
  mov::test::providers::DataProviderSet providers{*fake.network};
  mov::app::ProjectLayerListModel projects;
  mov::app::StationLayers layers;
  view::LayerId run = mov::test::app::add_run(
      projects, mov::test::app::run_of_five_days(), QStringLiteral("Run"));
  mov::app::RunPairs pairs{projects, layers};
  mov::app::SavedAnswers saved;
  std::unique_ptr<PairFetch> fetch =
      std::make_unique<PairFetch>(providers.refs(), saved, time, time);
};

/// Those days a week later.
[[nodiscard]] core::TimeRange a_week_later() {
  return mov::test::providers::span(five_days().begin() + 168h,
                                    five_days().end() + 168h);
}

}  // namespace

TEST_CASE("a gauge is asked for the run's own time", "[app][pair_fetch]") {
  Rig rig{answer};
  CHECK(rig.is<NotAsked>());
  CHECK_FALSE(rig.fetch->progress().has_value());
  rig.fetch->ask(rig.question());
  CHECK(rig.is<mov::app::Loading>());
  CHECK(rig.fetch->progress().has_value());
  REQUIRE(rig.ended());
  const PairHere& here = rig.here();
  CHECK((here.arrival.requested == five_days()));
  CHECK(here.arrival.station == mov::test::app::pensacola());
  CHECK((here.arrival.fetched == rig.time.now()));
  CHECK(std::holds_alternative<std::monostate>(here.newer));
  // On the run's datum.
  CHECK(sent_with(rig.fake, QStringLiteral("datum=NAVD")) > 0);
  CHECK(sent_with(rig.fake, QStringLiteral("begin_date=20200914")) > 0);
  CHECK(sent_with(rig.fake, hourly) == 0);

  SECTION("the same question is not asked again") {
    const auto sent = rig.fake.log->urls().size();
    rig.fetch->ask(rig.question());
    CHECK(rig.is<PairHere>());
    CHECK(rig.fake.log->urls().size() == sent);
  }
  SECTION("no question any more: its series go") {
    rig.fetch->ask(std::nullopt);
    CHECK(rig.is<NotAsked>());
  }
}

TEST_CASE("a gauge without six-minute values is asked for hourly ones",
          "[app][pair_fetch]") {
  SECTION("which it has") {
    Rig rig{[](const HttpRequest& r) {
      return asks_for(r, "water_level") ? no_data() : answer(r);
    }};
    rig.fetch->ask(rig.question());
    REQUIRE(rig.ended());
    REQUIRE(rig.is<PairHere>());
    CHECK(sent_with(rig.fake, hourly) > 0);

    // A refresh asks for what it had.
    const auto before = sent_with(rig.fake, six_minute);
    rig.fetch->refresh();
    REQUIRE(rig.ended());
    CHECK(rig.is<PairHere>());
    CHECK(sent_with(rig.fake, six_minute) == before);
  }
  SECTION("and has none of those either") {
    Rig rig{[](const HttpRequest& r) {
      return asks_for(r, "predictions") ? answer(r) : no_data();
    }};
    rig.fetch->ask(rig.question());
    REQUIRE(rig.ended());
    CHECK(rig.is<HasNone>());
    CHECK(sent_with(rig.fake, hourly) > 0);
  }
}

TEST_CASE("a request that failed says nothing of what a gauge has",
          "[app][pair_fetch]") {
  bool refuse = true;
  Rig rig{[&refuse](const HttpRequest& r) {
    return refuse ? refusal() : answer(r);
  }};
  rig.fetch->ask(rig.question());
  REQUIRE(rig.ended());
  CHECK(rig.is<mov::app::Failed>());
  CHECK(sent_with(rig.fake, hourly) == 0);

  refuse = false;
  rig.fetch->refresh();
  CHECK(rig.is<mov::app::Loading>());
  REQUIRE(rig.ended());
  CHECK(rig.is<PairHere>());

  refuse = true;
  rig.fetch->refresh();
  CHECK(rig.fetch->progress().has_value());
  CHECK(rig.is<PairHere>());  // they stay meanwhile
  REQUIRE(rig.ended());
  const auto* const why = std::get_if<mov::app::Unanswered>(&rig.here().newer);
  REQUIRE(why != nullptr);
  CHECK(std::holds_alternative<mov::app::Failed>(*why));
}

TEST_CASE("a cancelled fetch of a gauge", "[app][pair_fetch]") {
  bool hang = true;
  Rig rig{[&hang](const HttpRequest& r) {
    FakeResponse response = answer(r);
    if (hang) {
      response.when = Hang{};
    }
    return response;
  }};
  rig.fetch->ask(rig.question());
  REQUIRE(rig.hanging());
  rig.fetch->cancel();
  CHECK(rig.is<mov::app::Cancelled>());
  hang = false;
  rig.fetch->refresh();
  REQUIRE(rig.ended());
  REQUIRE(rig.is<PairHere>());

  SECTION("leaves what was there, without a word") {
    hang = true;
    rig.fetch->refresh();
    REQUIRE(rig.hanging());
    rig.fetch->cancel();
    CHECK(std::holds_alternative<std::monostate>(rig.here().newer));
  }
}

TEST_CASE("the answer to a question that is no more never comes",
          "[app][pair_fetch]") {
  Rig rig{[](const HttpRequest& r) {
    FakeResponse response = answer(r);
    response.when = Hang{};
    return response;
  }};
  rig.fetch->ask(rig.question());
  REQUIRE(rig.hanging());
  rig.fetch->ask(std::nullopt);
  static_cast<void>(rig.fake.transport->complete_all(answer));
  CHECK(mov::test::drive_until(
      [] { return mov::providers::Network::live_jobs() == 0; }, 30s));
  CHECK(rig.is<NotAsked>());
}

TEST_CASE("a run that is moved keeps its gauge's series until newer ones come",
          "[app][pair_fetch]") {
  Rig rig{answer};
  rig.fetch->ask(rig.question());
  REQUIRE(rig.ended());
  rig.fetch->ask(rig.question(a_week_later()));
  CHECK(rig.fetch->progress().has_value());
  CHECK((rig.here().arrival.requested == five_days()));
  REQUIRE(rig.ended());
  CHECK((rig.here().arrival.requested == a_week_later()));
}

TEST_CASE("series of another time do not stand in for ones that failed",
          "[app][pair_fetch]") {
  bool refuse = false;
  Rig rig{[&refuse](const HttpRequest& r) {
    return refuse ? refusal() : answer(r);
  }};
  rig.fetch->ask(rig.question());
  REQUIRE(rig.ended());
  refuse = true;
  rig.fetch->ask(rig.question(a_week_later()));
  REQUIRE(rig.ended());
  CHECK(rig.is<mov::app::Failed>());
}

TEST_CASE("a gauge's answer that the session has is not asked for",
          "[app][pair_fetch]") {
  Rig rig{answer};
  rig.fetch->ask(rig.question());
  REQUIRE(rig.ended());
  const auto kept = mov::app::saved_answer(
      rig.here().arrival, {}, *core::Location::make({.lat = 30, .lon = -87}));
  REQUIRE(kept != nullptr);
  const auto sent = rig.fake.log->urls().size();

  rig.saved.replace({kept});
  REQUIRE(rig.is<PairHere>());
  CHECK_FALSE(rig.fetch->progress().has_value());
  CHECK((rig.here().arrival.requested == five_days()));
  CHECK(rig.fake.log->urls().size() == sent);

  SECTION("a refresh asks, and then it is not given again") {
    rig.fetch->refresh();
    REQUIRE(rig.ended());
    CHECK(rig.fake.log->urls().size() > sent);
    rig.fetch->ask(std::nullopt);
    rig.fetch->ask(rig.question());
    CHECK(rig.fetch->progress().has_value());
  }
}
