// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The compare set over an open session's answers (docs/phase6-design.md §5;
// mov/app/compare_data.hpp, saved_answers.hpp): what a member takes from them,
// when the network is asked instead, and that Details and the comparison share
// the answers without one taking the other's, or an older one following a
// newer.

#include <QObject>
#include <QString>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "compare_data_rig.hpp"
#include "details_rig.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compare_undo.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "saved_answer_support.hpp"

namespace {

using mov::app::Cancelled;
using mov::app::CompareData;
using mov::app::CompareRange;
using mov::app::Failed;
using mov::app::Fetching;
using mov::app::instants_of;
using mov::app::Member;
using mov::app::MemberId;
using mov::app::Ready;
using mov::app::SettledRange;
using mov::app::SharedAnswer;
using mov::app::Waiting;
using mov::test::must;
using mov::test::app::answered;
using mov::test::app::Coops;
using mov::test::app::layer_of;
using mov::test::app::pensacola;
using mov::test::app::restore_choice;
using mov::test::app::river;
using mov::test::app::saved_buoy;
using mov::test::app::saved_pensacola;
using mov::test::app::saved_river;
using mov::test::app::test_now;
using mov::test::providers::answer;
using mov::test::providers::FakeResponse;
using mov::test::providers::hang;
using mov::test::providers::HttpRequest;
using mov::test::providers::is_coops;
using mov::test::providers::json;
namespace core = mov::core;
namespace fetch = mov::fetch;
namespace view = mov::view;
using namespace std::chrono_literals;

using Rig = mov::test::app::CompareDataRig;

/// Ended 3 h before now.
[[nodiscard]] core::Between settled_range() {
  return {.range =
              mov::test::providers::span(test_now() - 27h, test_now() - 3h)};
}

/// Fails every request at once, past any retry.
[[nodiscard]] FakeResponse refuse(const HttpRequest& /*r*/) {
  return json(R"({"error":{"message":"refused"}})", 400);
}

/// The members that a session kept, as its comparison is put back.
void put_back(Rig& rig, const std::vector<SharedAnswer>& answers) {
  mov::app::KeptMembers kept;
  std::ranges::transform(answers, kept.begin(), [](const SharedAnswer& a) {
    return mov::app::KeptMember{.choice = view::from_saved(a->asked().choice),
                                .shown = true};
  });
  rig.set.put_back(kept);
}

/// The saved answer that member `id` shows; null when it shows a fetch's data.
[[nodiscard]] SharedAnswer shown_answer(const Rig& rig, MemberId id) {
  return mov::app::saved_in(rig.fetched(id));
}

constexpr core::coops::ProductChoice hourly_observed =
    core::coops::ObservedLevel{.series = core::coops::Observed::hourly};

}  // namespace

TEST_CASE("a restored comparison takes the session's answers",
          "[app][compare_data][saved_answers]") {
  const std::vector<SharedAnswer> answers{
      answered(saved_pensacola(hourly_observed)), answered(saved_river()),
      answered(saved_buoy())};
  const bool catalog_first = GENERATE(true, false);
  INFO("catalog first " << catalog_first);
  Rig rig{hang, fetch::RetryPolicy::defaults(), catalog_first};
  rig.time.advance(std::chrono::days{365});
  rig.saved.replace(answers);
  put_back(rig, answers);
  const view::SavedAnswer& any = *answers.front();
  rig.compare->restore_range(any.parts().range);
  // As it was asked for, over the instants of then.
  const CompareRange saved = SettledRange{.asked = any.parts().range.range(),
                                          .at = any.parts().range.at()};
  CHECK(rig.range() == saved);
  rig.turn();
  REQUIRE(rig.land());
  const auto all_saved = [&] {
    for (std::size_t i = 0; i < answers.size(); ++i) {
      CAPTURE(i);
      const Member& member = must(rig.set.members()[i]);
      CHECK(shown_answer(rig, member.id) == answers[i]);
      CHECK(view::saved_choice(member.choice) == answers[i]->asked().choice);
    }
    CHECK(rig.sent() == 0);
  };
  all_saved();
  // The catalog, which lands after them or again, changes no question.
  rig.layers.install<Coops>(layer_of<Coops>(mov::test::app::coops_stations()));
  rig.turn();
  REQUIRE(rig.land());
  all_saved();

  SECTION("another range and back: the saved instants") {
    rig.compare->set_range(settled_range());
    rig.time.advance(CompareData::range_settle);
    REQUIRE(mov::test::drive_until([&] { return rig.sent() > 0; }, 10s));
    rig.compare->set_range(any.parts().range.range());
    rig.time.advance(CompareData::range_settle);
    REQUIRE(rig.land());
    CHECK(rig.range() == saved);
    const std::size_t sent = rig.sent();
    CHECK(shown_answer(rig, must(rig.set.members()[0]).id) == answers[0]);
    CHECK(shown_answer(rig, must(rig.set.members()[1]).id) == answers[1]);
    rig.time.advance(1h);
    CHECK(rig.sent() == sent);
  }
  SECTION("its own signals told nothing while the set was telling") {
    CHECK_FALSE(rig.told_inside_set);
  }
}

TEST_CASE("one gauge in Details and compared, on two datums",
          "[app][compare_data][saved_answers]") {
  const SharedAnswer above_navd =
      answered(saved_pensacola(hourly_observed, core::coops::Datum::navd88));
  const SharedAnswer above_mhhw =
      answered(saved_pensacola(hourly_observed, core::coops::Datum::mhhw));
  Rig rig{hang};
  rig.time.advance(48h);
  rig.saved.replace({above_navd, above_mhhw});
  restore_choice(rig, above_navd->asked().choice);
  put_back(rig, {above_mhhw});
  rig.compare->restore_range(above_mhhw->parts().range);
  rig.turn();
  REQUIRE(rig.settle());
  REQUIRE(rig.land());
  const MemberId id = must(rig.set.members()[0]).id;
  CHECK(shown_answer(rig, id) == above_mhhw);
  const auto* const details = std::get_if<Ready>(&rig.details.state());
  REQUIRE(details != nullptr);
  CHECK(source_of(details->arrival) == mov::app::SeriesSource{above_navd});
  CHECK(rig.sent() == 0);
}

TEST_CASE("a layer's setting leaves the saved curves, and sends nothing",
          "[app][compare_data][saved_answers][layer_settings]") {
  const SharedAnswer level = answered(saved_pensacola(hourly_observed));
  const SharedAnswer buoy = answered(saved_buoy());
  Rig rig{hang};
  rig.time.advance(48h);
  const view::LayerId layer = mov::test::app::add_table(
      rig.projects, mov::test::app::run_table(), QStringLiteral("run"));
  rig.saved.replace({level, buoy});
  mov::test::app::restore_choice(rig, level->asked().choice);
  put_back(rig, {level, buoy});
  rig.compare->restore_range(level->parts().range);
  const MemberId run =
      rig.add(view::ProjectStationRef{.layer = layer, .station = 0});
  rig.turn();
  REQUIRE(rig.settle());
  REQUIRE(rig.land());
  const MemberId gauge = must(rig.set.members()[0]).id;
  const auto shown_in_details = [&rig] {
    return std::get<Ready>(rig.details.state()).shown;
  };
  const auto details = shown_in_details();
  const auto compared = rig.ready(gauge).shown;
  const auto before = rig.ready(run).shown;
  const CompareRange range = rig.range();

  mov::test::app::shift(rig.projects, layer, 0.5, 1h);
  REQUIRE(mov::test::drive_until([&] { return rig.ready(run).shown != before; },
                                 30s));
  rig.projects.setModel(0, true);
  rig.projects.setShown(0, false);
  rig.turn();
  rig.time.advance(1h);
  REQUIRE(rig.settle());
  REQUIRE(rig.land());

  CHECK(shown_in_details() == details);
  CHECK(rig.ready(gauge).shown == compared);
  CHECK(shown_answer(rig, gauge) == level);
  CHECK(shown_answer(rig, must(rig.set.members()[1]).id) == buoy);
  CHECK(rig.range() == range);
  CHECK(rig.sent() == 0);
}

TEST_CASE("the first station compared brings its saved instants",
          "[app][compare_data][saved_answers]") {
  const SharedAnswer level = answered(saved_pensacola(hourly_observed));
  Rig rig{hang};
  rig.time.advance(48h);
  rig.saved.replace({level});
  restore_choice(rig, level->asked().choice);
  REQUIRE(rig.settle());
  const MemberId id = rig.add(pensacola());
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.range() ==
        CompareRange{SettledRange{.asked = level->parts().range.range(),
                                  .at = level->parts().range.at()}});
  CHECK(shown_answer(rig, id) == level);
  // Details' display, not one of its own.
  CHECK(rig.ready(id).shown == std::get<Ready>(rig.details.state()).shown);
  CHECK(rig.sent() == 0);
}

TEST_CASE("a restored comparison asks the network when it is told to",
          "[app][compare_data][saved_answers]") {
  const std::vector<SharedAnswer> answers{
      answered(saved_pensacola(hourly_observed)), answered(saved_buoy())};
  Rig rig{answer};
  rig.time.advance(5h);
  rig.saved.replace(answers);
  put_back(rig, answers);
  const view::SavedAnswer& any = *answers.front();
  rig.compare->restore_range(any.parts().range);
  const MemberId level = must(rig.set.members()[0]).id;
  const MemberId waves = must(rig.set.members()[1]).id;

  SECTION("Refresh: all, over the instants of now") {
    rig.turn();
    REQUIRE(rig.land());
    REQUIRE(rig.sent() == 0);
    rig.compare->refresh();
    rig.turn();
    REQUIRE(rig.land());
    CHECK(shown_answer(rig, level) == nullptr);
    CHECK(shown_answer(rig, waves) == nullptr);
    CHECK((instants_of(rig.range()) ==
           core::range_at(any.parts().range.range(), rig.time.now())));
  }
  SECTION("Retry of one that was stopped: over the instants of all") {
    rig.compare->cancel(level);
    rig.turn();
    REQUIRE(rig.land());
    CHECK(rig.shows<Cancelled>(level));
    REQUIRE(rig.sent() == 0);
    rig.compare->retry(level);
    rig.turn();
    REQUIRE(rig.land());
    CHECK(shown_answer(rig, level) == nullptr);
    CHECK(shown_answer(rig, waves) == answers[1]);
    CHECK((instants_of(rig.range()) == any.parts().range.at()));
  }
}

TEST_CASE("a compared site's series come, and its answer with them",
          "[app][compare_data][saved_answers]") {
  const SharedAnswer kept = answered(saved_river());
  Rig rig{hang};
  const MemberId id = rig.add(river());
  rig.turn();
  CHECK(rig.shows<Fetching>(id));
  REQUIRE(mov::test::drive_until([&] { return rig.sent() == 1; }, 10s));
  // The session is opened meanwhile.
  rig.saved.replace({kept});
  REQUIRE(rig.fake.transport->complete_all(answer));
  REQUIRE(rig.land());
  CHECK(shown_answer(rig, id) == kept);
  CHECK(rig.sent() == 1);
  CHECK(rig.idle());
}

// ---- Two askers of the same answers ----

namespace {

/// `rig` with a session opened hours after it was saved, whose `answers` are
/// compared and the first of them in Details as well; all shown.
void open_session(Rig& rig, const std::vector<SharedAnswer>& answers) {
  rig.time.advance(5h);
  rig.saved.replace(answers);
  const core::QueryRange& range = answers.front()->parts().range.range();
  // In one turn, as a restore is.
  const view::MemberChoice first =
      view::from_saved(answers.front()->asked().choice);
  rig.query.start_with(first);
  rig.selection.select(view::station_of(first));
  if (const auto* const fixed = std::get_if<core::Between>(&range)) {
    mov::test::app::choose_range(rig, *fixed);
  }
  put_back(rig, answers);
  rig.compare->restore_range(answers.front()->parts().range);
  rig.turn();
  REQUIRE(rig.settle());
  REQUIRE(rig.land());
  REQUIRE(rig.sent() == 0);
}

/// The member in slot `index`.
[[nodiscard]] MemberId member_at(const Rig& rig, std::size_t index) {
  return must(rig.set.members()[index]).id;
}

}  // namespace

TEST_CASE("Details gives back no answer that the comparison has newer data for",
          "[app][compare_data][saved_answers]") {
  const std::vector<SharedAnswer> answers{
      answered(saved_pensacola(hourly_observed)), answered(saved_buoy())};
  Rig rig{answer};
  open_session(rig, answers);
  rig.compare->refresh();
  rig.turn();
  REQUIRE(rig.land());
  REQUIRE(shown_answer(rig, member_at(rig, 0)) == nullptr);
  // Details asks for the same, and thinks better of it.
  rig.details.retry();
  rig.details.cancel();
  REQUIRE(rig.settle());
  // Another range, and back to the one refreshed.
  rig.compare->set_range(settled_range());
  rig.time.advance(CompareData::range_settle);
  REQUIRE(rig.land());
  rig.compare->set_range(answers.front()->parts().range.range());
  rig.time.advance(CompareData::range_settle);
  REQUIRE(rig.land());
  CHECK(shown_answer(rig, member_at(rig, 0)) == nullptr);
  CHECK(shown_answer(rig, member_at(rig, 1)) == nullptr);
}

TEST_CASE("a compared station's newer data stay, whatever Details puts back",
          "[app][compare_data][saved_answers]") {
  const std::vector<SharedAnswer> answers{
      answered(saved_pensacola(hourly_observed)), answered(saved_buoy())};
  Rig rig{answer};
  open_session(rig, answers);
  mov::app::CompareUndo undo{rig.set,
                             *rig.compare,
                             {.catalogs = rig.layers,
                              .projects = rig.projects,
                              .answers = &rig.saved}};
  rig.details.retry();
  // It leaves and comes back while Details waits, and may be asked again.
  rig.set.remove(member_at(rig, 0));
  rig.add(pensacola());
  const bool newer = GENERATE(false, true);
  INFO("asked again " << newer);
  if (newer) {
    rig.compare->cancel(member_at(rig, 0));
    rig.compare->retry(member_at(rig, 0));
  }
  rig.turn();
  REQUIRE(rig.land());
  const bool came = shown_answer(rig, member_at(rig, 0)) == nullptr;
  CHECK(came == newer);
  rig.details.cancel();
  REQUIRE(rig.settle());
  undo.clear();
  undo.undo();
  rig.time.advance(CompareData::range_settle);
  REQUIRE(rig.land());
  // Over the session's instants still, and never back to the older data.
  CHECK((instants_of(rig.range()) == answers.front()->parts().range.at()));
  CHECK((shown_answer(rig, member_at(rig, 0)) == nullptr) == newer);
  CHECK(shown_answer(rig, member_at(rig, 1)) == answers[1]);
}

TEST_CASE("newer data in Details leave the comparison its answer",
          "[app][compare_data][saved_answers]") {
  const std::vector<SharedAnswer> answers{
      answered(saved_pensacola(hourly_observed)), answered(saved_buoy())};
  Rig rig{answer};
  open_session(rig, answers);
  rig.details.retry();
  REQUIRE(rig.settle());
  const auto* const newer = std::get_if<Ready>(&rig.details.state());
  REQUIRE(newer != nullptr);
  // Of the hours until now: over other instants than the comparison's.
  REQUIRE((mov::app::requested_of(newer->arrival) !=
           answers.front()->parts().range.at()));
  rig.set.remove(member_at(rig, 0));
  rig.add(pensacola());
  rig.turn();
  REQUIRE(rig.land());
  CHECK(shown_answer(rig, member_at(rig, 0)) == answers.front());
}

// ---- A station that joins again ----

TEST_CASE("a station of the session joins with its saved choice",
          "[app][compare_data][saved_answers]") {
  const SharedAnswer level =
      answered(saved_pensacola(hourly_observed, core::coops::Datum::mhhw));
  const SharedAnswer waves =
      answered(saved_buoy(view::NdbcColumn::wave_height));
  Rig rig{hang};
  rig.time.advance(5h);
  rig.saved.replace({level, waves});
  // The buoy is selected, not the gauge.
  rig.select(mov::test::app::buoy());
  const MemberId id = rig.add(pensacola());
  rig.turn();
  REQUIRE(rig.land());
  CHECK(view::saved_choice(must(rig.set.members()[0]).choice) ==
        level->asked().choice);
  CHECK(shown_answer(rig, id) == level);
  CHECK(rig.sent() == 0);
}

// ---- Refresh, Retry and Fetch range ----

TEST_CASE("a refresh that brings nothing costs no curve",
          "[app][compare_data][saved_answers]") {
  const std::vector<SharedAnswer> answers{
      answered(saved_pensacola(hourly_observed)), answered(saved_buoy())};
  Rig rig{refuse};
  open_session(rig, answers);
  const CompareRange before = rig.range();
  const auto shows_answers = [&] {
    return std::ranges::all_of(
        std::array{std::size_t{0}, std::size_t{1}}, [&](std::size_t i) {
          return std::holds_alternative<Ready>(rig.state(member_at(rig, i))) and
                 shown_answer(rig, member_at(rig, i)) == answers[i];
        });
  };
  int without = 0;
  QObject::connect(rig.compare.get(), &CompareData::stateChanged, &rig.context,
                   [&] { without += static_cast<int>(not shows_answers()); });
  rig.compare->refresh();
  rig.turn();
  CHECK(rig.refreshes<Fetching>(member_at(rig, 0)));
  REQUIRE(rig.land());
  CHECK(without == 0);
  CHECK(shows_answers());
  CHECK(rig.range() == before);
  CHECK(rig.sent() > 0);
  // Why the old ones are there still.
  for (const std::size_t i : {0U, 1U}) {
    const mov::app::Unanswered* const why =
        rig.compare->not_refreshed(member_at(rig, i));
    REQUIRE(why != nullptr);
    CHECK(std::holds_alternative<Failed>(*why));
  }
  // It ends there: nothing more is asked by itself.
  const std::size_t sent = rig.sent();
  rig.time.advance(1h);
  CHECK(rig.sent() == sent);
}

TEST_CASE("a refresh that is given up costs no curve",
          "[app][compare_data][saved_answers]") {
  const std::vector<SharedAnswer> answers{
      answered(saved_pensacola(hourly_observed)), answered(saved_buoy())};
  Rig rig{hang};
  open_session(rig, answers);
  const CompareRange before = rig.range();
  rig.compare->refresh();
  rig.turn();
  REQUIRE(rig.refreshes<Fetching>(member_at(rig, 0)));
  rig.compare->cancel(member_at(rig, 0));
  rig.turn();
  CHECK_FALSE(rig.on_its_way(member_at(rig, 0)));
  // The other one may bring data of now yet.
  CHECK(rig.on_its_way(member_at(rig, 1)));
  CHECK_FALSE(rig.compare->can_refresh());
  // It leaves, or is given up as well.
  const bool leaves = GENERATE(false, true);
  INFO("leaves " << leaves);
  if (leaves) {
    rig.set.remove(member_at(rig, 1));
  } else {
    rig.compare->cancel(member_at(rig, 1));
  }
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.range() == before);
  CHECK(shown_answer(rig, member_at(rig, 0)) == answers[0]);
  const mov::app::Unanswered* const why =
      rig.compare->not_refreshed(member_at(rig, 0));
  REQUIRE(why != nullptr);
  CHECK(std::holds_alternative<Cancelled>(*why));
  if (not leaves) {
    CHECK(shown_answer(rig, member_at(rig, 1)) == answers[1]);
  }
  CHECK(rig.idle());
}

TEST_CASE("a refresh that brings one its data leaves the session's instants",
          "[app][compare_data][saved_answers]") {
  const std::vector<SharedAnswer> answers{
      answered(saved_pensacola(hourly_observed)), answered(saved_buoy())};
  bool gauges_work = false;
  Rig rig{[&gauges_work](const HttpRequest& r) {
    return gauges_work or not is_coops(r) ? answer(r) : refuse(r);
  }};
  open_session(rig, answers);
  CHECK(
      (rig.compare->session_instants() == answers.front()->parts().range.at()));
  rig.compare->refresh();
  CHECK(rig.compare->session_instants().has_value());
  rig.turn();
  REQUIRE(rig.land());
  rig.turn();
  REQUIRE(rig.land());
  CHECK_FALSE(rig.compare->session_instants().has_value());
  // It keeps its answer, which is said to be the one from before.
  CHECK(shown_answer(rig, member_at(rig, 0)) == answers[0]);
  const mov::app::Unanswered* const why =
      rig.compare->not_refreshed(member_at(rig, 0));
  REQUIRE(why != nullptr);
  CHECK(std::holds_alternative<Failed>(*why));
  CHECK(shown_answer(rig, member_at(rig, 1)) == nullptr);
  const CompareRange now = rig.range();
  CHECK((instants_of(now) != answers.front()->parts().range.at()));
  gauges_work = true;
  rig.compare->retry(member_at(rig, 0));
  rig.turn();
  REQUIRE(rig.land());
  CHECK(shown_answer(rig, member_at(rig, 0)) == nullptr);
  CHECK(rig.compare->not_refreshed(member_at(rig, 0)) == nullptr);
  CHECK(rig.range() == now);
}

namespace {

/// Asks `rig`'s comparison for `range` and lets it land.
void compare_over(Rig& rig, const core::QueryRange& range) {
  rig.compare->set_range(range);
  rig.time.advance(CompareData::range_settle);
  REQUIRE(rig.land());
}

/// The latest `hours`, as it was over the last ones before the tests' now.
[[nodiscard]] core::ResolvedRange latest(std::chrono::hours hours) {
  const core::QueryRange range =
      core::Latest{.span = must(core::WindowSpan::make(hours))};
  const auto at = core::range_at(range, test_now());
  REQUIRE(at.has_value());
  return mov::test::app::resolved(range, *at);
}

/// Where the clock puts `range` now.
[[nodiscard]] std::optional<core::TimeRange> of_now(
    const Rig& rig, const core::QueryRange& range) {
  const auto at = core::range_at(range, rig.time.now());
  return at ? std::optional{*at} : std::nullopt;
}

}  // namespace

TEST_CASE("the session's instants do not follow newer ones of another station",
          "[app][compare_data][saved_answers]") {
  const std::vector<SharedAnswer> answers{
      answered(saved_pensacola(hourly_observed)), answered(saved_buoy())};
  const core::QueryRange latest_days = answers.front()->parts().range.range();
  bool refused = false;
  Rig rig{[&refused](const HttpRequest& r) {
    return refused ? refuse(r) : answer(r);
  }};
  open_session(rig, answers);
  std::ignore = rig.set.clear();
  // Not of the session: the days until now, and its data come.
  rig.landed(river());
  REQUIRE((instants_of(rig.range()) == of_now(rig, latest_days)));
  const MemberId level = rig.landed(pensacola());
  CHECK(shown_answer(rig, level) == nullptr);

  SECTION("another range and back") {
    compare_over(rig, settled_range());
    compare_over(rig, latest_days);
    CHECK((instants_of(rig.range()) == of_now(rig, latest_days)));
    CHECK(shown_answer(rig, level) == nullptr);
    CHECK_FALSE(rig.compare->session_instants().has_value());
  }
  SECTION("a refresh in vain") {
    refused = true;
    const CompareRange before = rig.range();
    rig.time.advance(1h);
    rig.compare->refresh();
    rig.turn();
    REQUIRE(rig.land());
    rig.turn();
    REQUIRE(rig.land());
    CHECK(rig.range() == before);
    CHECK(shown_answer(rig, level) == nullptr);
    CHECK(rig.compare->not_refreshed(level) != nullptr);
  }
  SECTION("all taken out, and another of the session's put in") {
    std::ignore = rig.set.clear();
    const MemberId waves = rig.landed(mov::test::app::buoy());
    CHECK((instants_of(rig.range()) == of_now(rig, latest_days)));
    CHECK(shown_answer(rig, waves) == nullptr);
  }
  SECTION("another session") {
    std::ignore = rig.set.clear();
    rig.saved.replace(answers);
    const MemberId again = rig.landed(pensacola());
    CHECK(shown_answer(rig, again) == answers.front());
  }
}

TEST_CASE("each range has the session's instants for itself",
          "[app][compare_data][saved_answers]") {
  const SharedAnswer level = answered(saved_pensacola(hourly_observed));
  const SharedAnswer waves = answered(saved_buoy());
  const SharedAnswer level_day = mov::test::app::changed(
      level, [](view::SavedAnswerParts& a) { a.range = latest(24h); });
  const core::QueryRange days = level->parts().range.range();
  const core::QueryRange day = level_day->parts().range.range();
  Rig rig{answer};
  rig.time.advance(5h);
  rig.saved.replace({level, waves, level_day});
  rig.select(pensacola());
  rig.query.chooseRange(0);
  REQUIRE(rig.query.request().range == day);
  const MemberId of_day = rig.landed(pensacola());
  CHECK(shown_answer(rig, of_day) == level_day);
  // The days until now, for it stood at the day's instants.
  compare_over(rig, days);
  REQUIRE((instants_of(rig.range()) == of_now(rig, days)));
  // Of the day nothing newer was shown.
  compare_over(rig, day);
  CHECK(shown_answer(rig, of_day) == level_day);
  // Of the days it was, whoever is compared.
  std::ignore = rig.set.clear();
  rig.query.chooseRange(1);
  REQUIRE(rig.query.request().range == days);
  const MemberId of_days = rig.landed(mov::test::app::buoy());
  CHECK((instants_of(rig.range()) == of_now(rig, days)));
  CHECK(shown_answer(rig, of_days) == nullptr);
}

TEST_CASE("a set without the session's stations does not go back to its days",
          "[app][compare_data][saved_answers]") {
  const SharedAnswer level = answered(saved_pensacola(hourly_observed));
  const core::QueryRange days = level->parts().range.range();
  Rig rig{hang};
  open_session(rig, {level});
  const auto fails = [&rig](MemberId id) {
    REQUIRE(mov::test::drive_until(
        [&] {
          static_cast<void>(rig.fake.transport->complete_all(refuse));
          return rig.shows<Failed>(id);
        },
        10s));
    rig.turn();
  };
  SECTION("all taken out while a refresh is under way") {
    rig.compare->refresh();
    rig.turn();
    REQUIRE(rig.refreshes<Fetching>(member_at(rig, 0)));
    std::ignore = rig.set.clear();
    const MemberId other = rig.add(river());
    rig.turn();
    fails(other);
    CHECK(rig.shows<Failed>(other));
    CHECK((instants_of(rig.range()) == of_now(rig, days)));
    // The refresh brought nothing: the session's days are there still.
    std::ignore = rig.set.clear();
    const MemberId again = rig.landed(pensacola());
    CHECK(shown_answer(rig, again) == level);
  }
  SECTION("the session's taken out one by one") {
    const MemberId other = rig.add(river());
    rig.turn();
    fails(other);
    const CompareRange before = rig.range();
    rig.compare->refresh();
    rig.turn();
    rig.set.remove(member_at(rig, 0));
    // Nobody has newer data: the range is what it was, and is of now when the
    // first ones come.
    fails(other);
    CHECK(rig.range() == before);
    rig.compare->refresh();
    rig.turn();
    REQUIRE(mov::test::drive_until(
        [&] {
          static_cast<void>(rig.fake.transport->complete_all(answer));
          return not rig.on_its_way(other);
        },
        10s));
    CHECK((instants_of(rig.range()) == of_now(rig, days)));
  }
}

TEST_CASE("a member that was refreshed in vain takes another Retry",
          "[app][compare_data][saved_answers]") {
  const SharedAnswer level = answered(saved_pensacola(hourly_observed));
  bool refused = true;
  Rig rig{[&refused](const HttpRequest& r) {
    return refused ? refuse(r) : answer(r);
  }};
  open_session(rig, {level});
  const MemberId id = member_at(rig, 0);
  CHECK_FALSE(rig.compare->takes_retry(id));
  rig.compare->refresh();
  const auto went_back = [&] {
    rig.turn();
    return rig.compare->not_refreshed(id) != nullptr;
  };
  // As often as it is asked.
  for (int tries = 0; tries < 2; ++tries) {
    REQUIRE(mov::test::drive_until(went_back, 10s));
    CHECK(shown_answer(rig, id) == level);
    CHECK(rig.compare->takes_retry(id));
    const std::size_t sent = rig.sent();
    rig.compare->retry(id);
    CHECK(rig.refreshes<Waiting>(id));
    CHECK(shown_answer(rig, id) == level);
    rig.turn();
    REQUIRE(mov::test::drive_until([&] { return rig.sent() > sent; }, 10s));
  }
  REQUIRE(mov::test::drive_until(went_back, 10s));
  refused = false;
  rig.compare->retry(id);
  rig.turn();
  REQUIRE(rig.land());
  CHECK(shown_answer(rig, id) == nullptr);
  CHECK_FALSE(rig.compare->takes_retry(id));
}

TEST_CASE("over the same instants each goes back for itself",
          "[app][compare_data][saved_answers]") {
  const std::vector<SharedAnswer> answers{
      answered(saved_pensacola(hourly_observed), settled_range()),
      answered(saved_buoy(), settled_range())};
  Rig rig{
      [](const HttpRequest& r) { return is_coops(r) ? refuse(r) : answer(r); }};
  open_session(rig, answers);
  rig.compare->refresh();
  rig.turn();
  REQUIRE(rig.land());
  rig.turn();
  REQUIRE(rig.land());
  CHECK(shown_answer(rig, member_at(rig, 0)) == answers[0]);
  CHECK(rig.compare->not_refreshed(member_at(rig, 0)) != nullptr);
  CHECK(shown_answer(rig, member_at(rig, 1)) == nullptr);
  CHECK(rig.compare->not_refreshed(member_at(rig, 1)) == nullptr);
  // Its newer data stay when all are asked for again in vain.
  rig.compare->set_range(view::default_range);
  rig.time.advance(CompareData::range_settle);
  rig.compare->set_range(settled_range());
  rig.time.advance(CompareData::range_settle);
  REQUIRE(rig.land());
  CHECK(shown_answer(rig, member_at(rig, 0)) == answers[0]);
  CHECK(shown_answer(rig, member_at(rig, 1)) == nullptr);
}

TEST_CASE("a slot told of a saved answer goes on at once",
          "[app][compare_data][saved_answers]") {
  // The session is opened while the site's series are on their way: its answer
  // is given from inside the fetch that brings them.
  const SharedAnswer kept = answered(saved_river());
  Rig rig{hang};
  const MemberId id = rig.add(river());
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return rig.sent() == 1; }, 10s));
  rig.saved.replace({kept});
  std::function<void()> act;
  QObject::connect(rig.compare.get(), &CompareData::stateChanged, &rig.context,
                   [&](MemberId told) {
                     const auto* const state = rig.compare->state(told);
                     if (state != nullptr and act and
                         not std::holds_alternative<Fetching>(*state)) {
                       std::exchange(act, {})();
                     }
                   });
  const auto give = [&] {
    REQUIRE(rig.fake.transport->complete_all(answer));
    REQUIRE(mov::test::drive_until([&] { return act == nullptr; }, 10s));
    rig.turn();
  };
  SECTION("Cancel") {
    act = [&] { rig.compare->cancel(id); };
    give();
    REQUIRE(rig.land());
    CHECK(rig.shows<Cancelled>(id));
  }
  SECTION("Cancel and Retry: the network") {
    act = [&] {
      rig.compare->cancel(id);
      rig.compare->retry(id);
    };
    give();
    CHECK(rig.shows<Fetching>(id));
    rig.compare->cancel(id);
    rig.turn();
    REQUIRE(rig.land());
    CHECK(shown_answer(rig, id) == kept);
  }
  SECTION("it leaves") {
    act = [&] { rig.set.remove(id); };
    give();
    CHECK(rig.compare->state(id) == nullptr);
    CHECK(rig.compare->range() == nullptr);
  }
  SECTION("another range") {
    act = [&] { rig.compare->set_range(settled_range()); };
    give();
    rig.time.advance(CompareData::range_settle);
    CHECK(rig.shows<Fetching>(id));
  }
  SECTION("another session") {
    act = [&] { rig.saved.replace({}); };
    give();
    REQUIRE(rig.land());
    // What it was given stays until something is asked.
    CHECK(shown_answer(rig, id) == kept);
  }
}

TEST_CASE("a catalog that lands while the network is asked",
          "[app][compare_data][saved_answers]") {
  const SharedAnswer level = answered(saved_pensacola(hourly_observed));
  Rig rig{hang};
  open_session(rig, {level});
  rig.compare->refresh();
  rig.turn();
  REQUIRE(rig.refreshes<Fetching>(member_at(rig, 0)));
  // Another list of the same: the user still waits for newer data.
  rig.layers.install<Coops>(layer_of<Coops>(mov::test::app::coops_stations()));
  rig.turn();
  CHECK(rig.refreshes<Fetching>(member_at(rig, 0)));
  CHECK(shown_answer(rig, member_at(rig, 0)) == level);
}

TEST_CASE("what a station no longer offers is said of its member",
          "[app][compare_data][saved_answers]") {
  const SharedAnswer level =
      answered(saved_pensacola(hourly_observed, core::coops::Datum::navd88));
  const auto poorer = [] {
    return layer_of<Coops>(mov::test::app::catalog_of<Coops>(
        mov::test::app::catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute", "hourly"], "datums_offered": ["MSL"],
           "datums": {}}})")));
  };
  const view::NoLongerOffered navd{core::coops::Datum::navd88};
  Rig rig{hang, fetch::RetryPolicy::defaults(), false};
  rig.saved.replace({level});
  const bool catalog_first = GENERATE(true, false);
  INFO("catalog first " << catalog_first);
  if (catalog_first) {
    rig.layers.install<Coops>(poorer());
  }
  if (GENERATE(true, false)) {
    put_back(rig, {level});
  } else {
    rig.add(pensacola());
  }
  if (not catalog_first) {
    CHECK_FALSE(must(rig.set.members()[0]).gone.has_value());
    rig.layers.install<Coops>(poorer());
  }
  CHECK(must(rig.set.members()[0]).gone == navd);
  // It is not forgotten by a Clear and an Undo, nor by the next list.
  const mov::app::KeptMembers kept = rig.set.clear();
  rig.set.put_back(kept);
  CHECK(must(rig.set.members()[0]).gone == navd);
  rig.layers.install<Coops>(poorer());
  CHECK(must(rig.set.members()[0]).gone == navd);
}

TEST_CASE("Fetch range asks for what the saved answers did not reach",
          "[app][compare_data][saved_answers]") {
  const bool short_of_it = GENERATE(true, false);
  INFO("short of its range " << short_of_it);
  const core::Between range{
      .range = mov::test::providers::span(
          test_now() - 24h, test_now() + (short_of_it ? 24h : -1h))};
  const SharedAnswer level =
      answered(saved_pensacola(core::coops::ObservedVsPredicted{}), range);
  Rig rig{answer};
  open_session(rig, {level});
  rig.compare->set_range(range);
  rig.time.advance(CompareData::range_settle);
  REQUIRE(rig.land());
  CHECK((shown_answer(rig, member_at(rig, 0)) == nullptr) == short_of_it);
  CHECK((rig.sent() > 0) == short_of_it);
}
