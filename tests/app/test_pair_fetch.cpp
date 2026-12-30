// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <QObject>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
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
#include "mov/core/provider/usgs.hpp"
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
using mov::app::StandsIn;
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
            .series = {.gauge = mov::test::app::pensacola_gauge(),
                       .series = core::Quantity::water_level},
            .range = range};
  }
  /// Runs the loop until nothing is under way.
  [[nodiscard]] bool ended() {
    return mov::test::drive_until(
        [this] {
          time.advance(0ms);
          return not fetch->progress();
        },
        30s);
  }
  [[nodiscard]] bool hanging() {
    return mov::test::drive_until(
        [this] {
          time.advance(0ms);
          return fake.transport->hanging() > 0;
        },
        30s);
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

[[nodiscard]] const mov::app::FetchedArrival& must_have(
    const mov::app::FetchedArrival* arrival) {
  REQUIRE(arrival != nullptr);
  return *arrival;
}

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
    const auto* const none = std::get_if<HasNone>(&rig.fetch->state());
    REQUIRE(none != nullptr);
    CHECK((*none ==
           HasNone{.series = rig.question().series, .range = five_days()}));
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
  const auto* const why =
      std::get_if<mov::app::WhyNotRefreshed>(&rig.here().newer);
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
  REQUIRE(rig.is<StandsIn>());
  CHECK(rig.fetch->progress().has_value());
  CHECK((must_have(rig.fetch->arrival()).requested == five_days()));

  SECTION("which take their place") {
    REQUIRE(rig.ended());
    CHECK((rig.here().arrival.requested == a_week_later()));
  }
  SECTION("and has them again when it is moved back, without a request") {
    const auto sent = rig.fake.log->urls().size();
    rig.fetch->ask(rig.question());
    CHECK((rig.here().arrival.requested == five_days()));
    CHECK_FALSE(rig.fetch->progress().has_value());
    rig.time.advance(0ms);
    CHECK(rig.fake.log->urls().size() == sent);
  }
}

TEST_CASE("the network is asked in the next turn, for the last question",
          "[app][pair_fetch]") {
  Rig rig{answer};
  rig.fetch->ask(rig.question());
  CHECK(rig.is<mov::app::Loading>());
  CHECK(rig.fake.log->urls().empty());

  SECTION("of several in one") {
    rig.fetch->ask(rig.question(a_week_later()));
    REQUIRE(rig.ended());
    CHECK((rig.here().arrival.requested == a_week_later()));
    CHECK(sent_with(rig.fake, QStringLiteral("begin_date=20200914")) == 0);
  }
  SECTION("unless it is cancelled before") {
    rig.fetch->cancel();
    CHECK(rig.is<mov::app::Cancelled>());
    CHECK_FALSE(rig.fetch->progress().has_value());
    rig.time.advance(0ms);
    CHECK(rig.fake.log->urls().empty());
    rig.fetch->refresh();
    REQUIRE(rig.ended());
    CHECK(rig.is<PairHere>());
  }
}

TEST_CASE("only its progress is told of apart", "[app][pair_fetch]") {
  Rig rig{answer};
  rig.fetch->ask(rig.question());
  REQUIRE(rig.ended());
  int changed = 0;
  int progressed = 0;
  QObject::connect(rig.fetch.get(), &PairFetch::changed, rig.fetch.get(),
                   [&] { ++changed; });
  QObject::connect(rig.fetch.get(), &PairFetch::progressed, rig.fetch.get(),
                   [&] { ++progressed; });
  rig.fetch->refresh();
  CHECK(changed == 0);
  CHECK(progressed > 0);
  REQUIRE(rig.ended());
  CHECK(changed == 1);  // the newer series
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

TEST_CASE("blank values are no values of a gauge", "[app][pair_fetch]") {
  // CO-OPS sends the times of a gauge that was out of order, without values.
  Rig rig{[](const HttpRequest& r) {
    if (not asks_for(r, "water_level")) {
      return answer(r);
    }
    return mov::test::providers::json(
        R"({"metadata":{"id":"8729840"},"data":[
{"t":"2020-09-14 00:00","v":"","s":"","f":"1,1,1,1","q":"p"},
{"t":"2020-09-14 00:06","v":"","s":"","f":"1,1,1,1","q":"p"}]})");
  }};
  rig.fetch->ask(rig.question());
  REQUIRE(rig.ended());
  CHECK(sent_with(rig.fake, hourly) > 0);
  CHECK(rig.is<PairHere>());
}

TEST_CASE("a USGS site without the series that was asked for has none",
          "[app][pair_fetch]") {
  // Another one, or none at all.
  const bool continuous = GENERATE(true, false);
  CAPTURE(continuous);
  Rig rig{[continuous](const HttpRequest& r) {
    if (not continuous or
        not r.url.toString().contains(QStringLiteral("data_type="))) {
      return mov::test::providers::usgs_answer(r, continuous);
    }
    // Its gage height alone, which is above its own zero.
    return mov::test::providers::json(
        R"({"type":"FeatureCollection","features":[
{"type":"Feature","id":"8a83eb3a3cbc4087b0c201cf07c0c76d","geometry":null,
 "properties":{"id":"8a83eb3a3cbc4087b0c201cf07c0c76d","parameter_code":"00065",
  "parameter_name":"Gage height","statistic_id":"00011","primary":"Primary",
  "unit_of_measure":"ft","begin":"2007-10-01T05:00:00+00:00",
  "end":"2026-10-15T09:50:00+00:00","sublocation_identifier":null,
  "web_description":null}}],"numberReturned":1,"links":[]})");
  }};
  const PairQuestion above_navd88{
      .choice =
          {.first =
               view::UsgsChoice{
                   .station =
                       mov::test::providers::station<mov::test::app::Usgs>(
                           "USGS-01646500"),
                   .series =
                       view::UsgsPending{
                           .wish =
                               core::usgs::ByParameter{
                                   .parameter =
                                       core::usgs::ParameterCode::make("62620")
                                           .value()}},
                   .datum_by = view::DatumBy::follows_run}},
      .series = {.gauge =
                     view::CatalogRef<mov::test::app::Usgs>{
                         .id = mov::test::providers::station<
                             mov::test::app::Usgs>("USGS-01646500")},
                 .series = core::Quantity::water_level},
      .range = mov::test::providers::span(mov::test::app::test_now() - 24h,
                                          mov::test::app::test_now())};
  rig.fetch->ask(above_navd88);
  REQUIRE(rig.ended());
  CHECK(rig.is<HasNone>());
}
