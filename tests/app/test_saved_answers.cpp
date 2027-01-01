// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The open session's answers (mov/app/saved_answers.hpp; docs/phase6-design.md
// section 5): the table, and Details restored from it with a transport that
// nothing may reach. What a run fetched and showed is kept as a session keeps
// it, and another run shows it: before and after the catalog, a year later,
// refreshed, and with a refresh that fails.

#include <QObject>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "details_rig.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/usgs_sites.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"
#include "saved_answer_support.hpp"

namespace {

using mov::app::Details;
using mov::app::FetchedArrival;
using mov::app::Ready;
using mov::app::SavedAnswers;
using mov::app::SharedAnswer;
using mov::test::must;
using mov::test::app::answered;
using mov::test::app::buoy;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::changed;
using mov::test::app::Coops;
using mov::test::app::coops_stations;
using mov::test::app::kept_by;
using mov::test::app::kept_name;
using mov::test::app::kept_place;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::pensacola;
using mov::test::app::ref;
using mov::test::app::resolved;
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
using mov::test::providers::json;
namespace cc = mov::core::coops;
namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

using Rig = mov::test::app::DetailsRig;
using Role = mov::app::SeriesListModel::Role;

constexpr auto a_year = std::chrono::days{365};

constexpr cc::ProductChoice hourly_observed =
    cc::ObservedLevel{.series = cc::Observed::hourly};

constexpr cc::ProductChoice hourly_predicted =
    cc::PredictedLevel{.interval = cc::PredictionInterval::sixty};

/// The answer that `rig`'s Details shows; null when it shows a fetch's data.
[[nodiscard]] SharedAnswer shown_answer(const Rig& rig) {
  const auto* const ready = std::get_if<Ready>(&rig.details.state());
  REQUIRE(ready != nullptr);
  return mov::app::saved_in(std::get<FetchedArrival>(ready->arrival));
}

/// The rows of Details' series, one text for each.
[[nodiscard]] QStringList series_rows(Rig& rig) {
  QStringList rows;
  for (int row = 0; row < rig.details.series()->rowCount({}); ++row) {
    rows.push_back(rig.series_role(row, Role::LabelRole) + u' ' +
                   rig.series_role(row, Role::UnitRole) + u' ' +
                   rig.series_role(row, Role::DatumRole));
  }
  return rows;
}

[[nodiscard]] view::Question asked_by(const Rig& rig) {
  return must(view::question_of(rig.query.request()));
}

/// Fails every request at once, past any retry.
[[nodiscard]] FakeResponse refuse(const HttpRequest& /*r*/) {
  return json(R"({"error":{"message":"refused"}})", 400);
}

/// Pensacola without predictions, or without NAVD88.
void install_pensacola(Rig& rig, std::string_view capabilities) {
  rig.layers.install<Coops>(layer_of<Coops>(catalog_of<Coops>(catalog_text(
      "noaa_coops", std::string{R"({"id": "8729840", "name": "Pensacola",
 "lon": -87.2112, "lat": 30.4044, "coops": )"} +
                        std::string{capabilities} + "}"))));
}

}  // namespace

TEST_CASE("the table of saved answers", "[app][saved_answers]") {
  const SharedAnswer level = answered(saved_pensacola());
  const SharedAnswer waves = answered(saved_buoy());
  // The same question, over other instants: Details' answer and a compared
  // station's.
  const SharedAnswer later = changed(level, [](view::SavedAnswerParts& a) {
    const core::TimeRange& at = a.range.at();
    a.range = resolved(a.range.range(), mov::test::providers::span(
                                            at.begin() + 1h, at.end() + 1h));
  });
  SavedAnswers saved;
  int replaced = 0;
  QObject::connect(&saved, &SavedAnswers::replaced, [&] { ++replaced; });
  CHECK(saved.find(level->asked()) == nullptr);
  saved.replace({level, waves, later});
  CHECK(replaced == 1);

  SECTION("found by question, and by instants") {
    CHECK(saved.find(level->asked()) == level);
    CHECK(saved.find(waves->asked()) == waves);
    CHECK(saved.find(level->asked(), level->parts().range.at()) == level);
    CHECK(saved.find(level->asked(), later->parts().range.at()) == later);
    CHECK(saved.find(waves->asked(), later->parts().range.at()) == nullptr);
    CHECK(saved.find({.range = level->parts().range.range(),
                      .choice = saved_pensacola(hourly_observed)}) == nullptr);
  }
  SECTION("newer data over the same instants: given to nobody") {
    saved.newer_came(level->asked(), level->parts().range.at());
    CHECK(saved.find(level->asked(), level->parts().range.at()) == nullptr);
    // Nor to who asks for no instants, though another is over others.
    CHECK(saved.find(level->asked()) == nullptr);
    CHECK(saved.find(level->asked(), later->parts().range.at()) == later);
    CHECK(saved.find(waves->asked()) == waves);
  }
  SECTION("newer data over other instants: given to who names its own") {
    const core::TimeRange now =
        mov::test::providers::span(later->parts().range.at().begin() + 1h,
                                   later->parts().range.at().end() + 1h);
    saved.newer_came(level->asked(), now);
    CHECK(saved.find(level->asked()) == nullptr);
    CHECK(saved.find(level->asked(), level->parts().range.at()) == level);
    CHECK(saved.find(level->asked(), later->parts().range.at()) == later);
    // And over its own, before or after.
    saved.newer_came(level->asked(), level->parts().range.at());
    saved.newer_came(level->asked(), now);
    CHECK(saved.find(level->asked(), level->parts().range.at()) == nullptr);
  }
  SECTION("the station is known whatever became of its answer") {
    if (GENERATE(false, true)) {
      saved.newer_came(level->asked(), level->parts().range.at());
    }
    CHECK(saved.place_of(pensacola()) ==
          SavedAnswers::Place{.name = kept_name(), .location = kept_place()});
    CHECK(saved.choice_of(pensacola(), level->parts().range.range()) ==
          level->asked().choice);
    CHECK_FALSE(saved.place_of(river()).has_value());
    CHECK(saved.choice_of(river(), level->parts().range.range()) ==
          std::nullopt);
  }
  SECTION("of two choices of a station the one over the range") {
    const core::QueryRange instants =
        core::Between{.range = level->parts().range.at()};
    const SharedAnswer hourly =
        changed(level, [&instants](view::SavedAnswerParts& a) {
          a.range = resolved(instants, a.range.at());
          std::get<view::CoopsAnswer>(a.choice).wish.product = hourly_observed;
        });
    saved.replace({level, hourly});
    CHECK(saved.choice_of(pensacola(), level->parts().range.range()) ==
          level->asked().choice);
    CHECK(saved.choice_of(pensacola(), instants) == hourly->asked().choice);
    CHECK(saved.choice_of(pensacola(),
                          view::range_of(view::RangePreset::last_24_hours)) ==
          level->asked().choice);
  }
  SECTION("another session's, and none") {
    saved.newer_came(waves->asked(), waves->parts().range.at());
    saved.replace({waves});
    CHECK(saved.find(waves->asked()) == waves);
    CHECK(saved.find(level->asked()) == nullptr);
    saved.replace({});
    CHECK(saved.find(waves->asked()) == nullptr);
    CHECK_FALSE(saved.place_of(buoy()).has_value());
    CHECK(replaced == 3);
  }
}

TEST_CASE("what a file asks is sent as far as one budget goes",
          "[app][saved_answers]") {
  const view::Question level{
      .range = view::range_of(view::RangePreset::last_5_days),
      .choice = saved_pensacola()};
  const view::Question waves{.range = level.range, .choice = saved_buoy()};
  const view::ProjectStationRef run{.layer = view::LayerId{1}, .station = 0};
  SavedAnswers saved;
  CHECK(saved.budget_for(level) == nullptr);
  saved.limit({{.station = pensacola(), .range = level.range},
               {.station = run, .range = std::nullopt}});
  mov::app::RequestBudget* const budget = saved.budget_for(level);
  REQUIRE(budget != nullptr);
  CHECK(saved.budget_for(run) == budget);  // one for all
  CHECK(saved.budget_for(waves) == nullptr);
  CHECK(budget->take(mov::app::RequestBudget::whole));
  CHECK_FALSE(budget->take(1));

  // Another range is the user's question.
  CHECK(saved.budget_for(
            {.range = view::range_of(view::RangePreset::last_24_hours),
             .choice = level.choice}) == nullptr);
  saved.lift(pensacola());
  CHECK(saved.budget_for(level) == nullptr);
  CHECK(saved.budget_for(run) == budget);
  saved.replace({});
  CHECK(saved.budget_for(run) == nullptr);
}

TEST_CASE("what a fetch brought is kept as an answer", "[app][saved_answers]") {
  Rig rig{answer};
  restore_choice(rig, saved_river());
  REQUIRE(rig.settle());
  const SharedAnswer kept = kept_by(rig);
  CHECK(kept->parts().fetched == test_now());
  CHECK((kept->parts().range.at() ==
         core::range_at(kept->parts().range.range(), test_now())));
  CHECK(kept->parts().name == kept_name());
  CHECK(kept->parts().location == kept_place());
  CHECK(std::get<view::UsgsAnswer>(kept->parts().choice).series ==
        mov::test::usgs::by("00065"));
  REQUIRE(kept->parts().inputs.size() == 1);
  CHECK(kept->parts().inputs.front().series.size() == 3);

  // Kept again after a restore: the same answer, no copy.
  Rig again{hang};
  again.saved.replace({kept});
  restore_choice(again, kept->asked().choice);
  REQUIRE(again.settle());
  CHECK(kept_by(again) == kept);
}

TEST_CASE("a session's answer is shown and nothing is sent",
          "[app][saved_answers][details]") {
  const view::SavedChoice choice =
      GENERATE(saved_pensacola(hourly_observed, cc::Datum::navd88),
               saved_pensacola(hourly_predicted, cc::Datum::mhhw),
               saved_pensacola(cc::ObservedVsPredicted{}, cc::Datum::mllw),
               saved_buoy(view::NdbcColumn::wave_height), saved_river());
  INFO("choice " << choice.index());
  // The river's parameter is chosen once its series are here.
  const bool chosen = not std::holds_alternative<view::SavedUsgs>(choice);
  Rig before{answer};
  restore_choice(before, choice);
  REQUIRE(before.settle());
  REQUIRE(before.details.kind() == Details::Kind::Ready);
  const SharedAnswer kept = kept_by(before);
  // The station offers it: nothing fell to a default.
  CHECK(view::same_choice(kept->asked().choice, choice) == chosen);

  // A year later "the latest 3 days" are the saved ones still.
  const bool catalog_first = GENERATE(true, false);
  INFO("catalog first " << catalog_first);
  Rig rig{hang, catalog_first, test_now() + a_year};
  rig.set_zone("UTC");
  rig.saved.replace({kept});
  restore_choice(rig, kept->asked().choice);
  REQUIRE(rig.settle());
  const auto same_as_before = [&] {
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(shown_answer(rig) == kept);
    CHECK(series_rows(rig) == series_rows(before));
    CHECK(rig.stat_values() == before.stat_values());
    CHECK(rig.details.unitLine() == before.details.unitLine());
    CHECK(rig.details.seriesTitle() == before.details.seriesTitle());
    CHECK(rig.details.fetchAge() == QStringLiteral("Saved Oct 1, 2026, 03:00"));
    CHECK(asked_by(rig) == kept->asked());
    CHECK(rig.sent() == 0);
  };
  same_as_before();
  // The catalog lands, or lands again: the same question, answered.
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  same_as_before();
  CHECK(rig.query.goneNote().isEmpty());
  // The query is what it was: the choice was not lost by saving before.
  CHECK(asked_by(rig) == kept->asked());
  // A restored datum is not the user's pick (decision 153).
  CHECK_FALSE(rig.query.picked_datum().has_value());
}

TEST_CASE("a station that no catalog holds is named as it was saved",
          "[app][saved_answers][details]") {
  Rig rig{hang, false};
  int told = 0;
  QObject::connect(&rig.details, &Details::headerChanged, [&] { ++told; });
  rig.select(pensacola());
  CHECK(rig.details.stationName() == QStringLiteral("8729840"));
  CHECK(rig.details.position().isEmpty());
  told = 0;
  rig.saved.replace({answered(saved_pensacola())});
  CHECK(told > 0);
  CHECK(rig.details.stationName() == QStringLiteral("As it was saved"));
  CHECK(rig.details.position() == QStringLiteral("12.500° N, 45.250° W"));
  // The catalog knows better.
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  CHECK(rig.details.stationName() == QStringLiteral("Pensacola"));
}

TEST_CASE("every column of a saved buoy file",
          "[app][saved_answers][details]") {
  Rig before{answer};
  restore_choice(before, saved_buoy());
  REQUIRE(before.settle());
  Rig rig{hang};
  rig.saved.replace({kept_by(before)});
  restore_choice(rig, saved_buoy());
  REQUIRE(rig.settle());
  int shown = 0;
  for (const view::NdbcColumn column :
       {view::NdbcColumn::wind_speed, view::NdbcColumn::wind_direction,
        view::NdbcColumn::wave_height, view::NdbcColumn::air_pressure,
        view::NdbcColumn::water_temperature, view::NdbcColumn::water_level}) {
    INFO("column " << static_cast<int>(column));
    for (Rig* const one : {&before, &rig}) {
      one->query.chooseProduct(static_cast<int>(column));
      one->time.advance(0ms);
      REQUIRE(mov::test::drive_until(
          [one] {
            const auto* const ready = std::get_if<Ready>(&one->details.state());
            return ready != nullptr and ready->inputs == one->inputs();
          },
          10s));
    }
    CHECK(series_rows(rig) == series_rows(before));
    CHECK(rig.stat_values() == before.stat_values());
    shown += static_cast<int>(rig.details.series()->rowCount({}) > 0);
  }
  CHECK(shown >= 4);
  CHECK(rig.sent() == 0);
}

TEST_CASE("a parameter picked from the saved menu of a site",
          "[app][saved_answers][details]") {
  const SharedAnswer kept = answered(saved_river());
  Rig rig{hang};
  rig.saved.replace({kept});
  restore_choice(rig, kept->asked().choice);
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK_FALSE(rig.query.seriesPending());
  const mov::app::MenuListModel& menu = *rig.query.productMenu();
  REQUIRE(menu.count() > 1);
  // Another parameter is another question: its data are asked for, not the
  // site's series again.
  const int other = menu.chosenIndex() == 0 ? 1 : 0;
  rig.query.chooseProduct(
      menu.data(menu.index(other), mov::app::MenuListModel::RowRole).toInt());
  rig.time.advance(0ms);
  CHECK(rig.details.kind() == Details::Kind::Loading);
  REQUIRE(mov::test::drive_until([&] { return rig.sent() > 0; }, 10s));
  CHECK_FALSE(rig.fake.log->requests.front().url.toString().contains(
      QStringLiteral("data_type=")));
  // And back again, before it came.
  rig.query.chooseProduct(
      menu.data(menu.index(1 - other), mov::app::MenuListModel::RowRole)
          .toInt());
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  CHECK(shown_answer(rig) == kept);
}

TEST_CASE("newer data are asked for, and the saved ones stay until they come",
          "[app][saved_answers][details]") {
  const SharedAnswer kept = answered(saved_pensacola(hourly_observed));
  bool refused = true;
  Rig rig{[&refused](const HttpRequest& r) {
            return refused ? refuse(r) : answer(r);
          },
          true, test_now() + 5h};
  rig.saved.replace({kept});
  restore_choice(rig, kept->asked().choice);
  REQUIRE(rig.settle());
  REQUIRE(shown_answer(rig) == kept);
  CHECK(rig.details.refreshNote().isEmpty());

  rig.details.refresh();
  REQUIRE(rig.details.refreshing());
  CHECK(shown_answer(rig) == kept);
  SECTION("they do not come") {
    REQUIRE(rig.settle());
    CHECK(rig.sent() > 0);
    CHECK(shown_answer(rig) == kept);
    CHECK(rig.details.notRefreshed() ==
          "Not refreshed: NOAA CO-OPS couldn't provide this data.");
    // Once more, and this time they do.
    refused = false;
    rig.details.refresh();
    CHECK(rig.details.notRefreshed().isEmpty());
    REQUIRE(rig.settle());
    CHECK(shown_answer(rig) == nullptr);
    CHECK(rig.details.notRefreshed().isEmpty());
    // The older ones are not given again, whatever is selected meanwhile.
    rig.select(buoy());
    REQUIRE(rig.settle());
    restore_choice(rig, kept->asked().choice);
    REQUIRE(rig.settle());
    CHECK(shown_answer(rig) == nullptr);
  }
  SECTION("the user gives up waiting") {
    rig.details.cancel();
    CHECK_FALSE(rig.details.refreshing());
    CHECK(shown_answer(rig) == kept);
    CHECK(rig.details.notRefreshed().isEmpty());
    CHECK_FALSE(rig.fetch.loading());
    // Another station and back: a question of its own.
    rig.select(buoy());
    REQUIRE(rig.settle());
    restore_choice(rig, kept->asked().choice);
    REQUIRE(rig.settle());
    CHECK(shown_answer(rig) == kept);
  }
  SECTION("a station selected meanwhile has none to show") {
    rig.select(buoy());
    CHECK_FALSE(rig.details.refreshing());
    REQUIRE(rig.settle());
    CHECK(rig.details.kind() == Details::Kind::Failed);
    CHECK(rig.details.notRefreshed().isEmpty());
  }
}

TEST_CASE("what a station no longer offers is said, and something else fetched",
          "[app][saved_answers][details]") {
  const auto [choice, capabilities, note] =
      GENERATE(table<view::SavedChoice, std::string_view, QString>(
          {{saved_pensacola(hourly_observed),
            R"({"observed": ["six_minute"], "datums_offered": ["MSL", "NAVD88"],
                "datums": {"NAVD88": -0.09}})",
            QStringLiteral(
                "This station no longer offers Observed only, hourly")},
           {saved_pensacola(hourly_observed, cc::Datum::navd88),
            R"({"observed": ["six_minute", "hourly"],
                "datums_offered": ["MSL"], "datums": {}})",
            QStringLiteral("This station no longer offers NAVD88")}}));
  INFO(note.toStdString());
  const bool catalog_first = GENERATE(true, false);
  Rig rig{answer, false};
  rig.saved.replace({answered(choice)});
  if (catalog_first) {
    install_pensacola(rig, capabilities);
  }
  restore_choice(rig, choice);
  if (not catalog_first) {
    REQUIRE(rig.settle());
    // Until the catalog says otherwise, it is what was saved.
    CHECK(shown_answer(rig) != nullptr);
    CHECK(rig.query.goneNote().isEmpty());
    install_pensacola(rig, capabilities);
    rig.time.advance(0ms);
  }
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(shown_answer(rig) == nullptr);
  CHECK(rig.sent() > 0);
  CHECK(rig.query.goneNote() == note);
  // Said until the user chooses.
  rig.query.chooseDatum(-1);
  CHECK(rig.query.goneNote() == note);
  rig.query.chooseDatum(0);
  CHECK(rig.query.goneNote().isEmpty());
}

TEST_CASE("New forgets the session's answers",
          "[app][saved_answers][details]") {
  const SharedAnswer kept = answered(saved_pensacola());
  Rig rig{answer, true, test_now() + 5h};
  rig.saved.replace({kept});
  restore_choice(rig, kept->asked().choice);
  REQUIRE(rig.settle());
  REQUIRE(shown_answer(rig) == kept);
  rig.saved.replace({});
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(shown_answer(rig) == nullptr);
  CHECK(rig.details.fetchAge() == QStringLiteral("Updated just now"));
}

TEST_CASE("a slot of the restored state may go on",
          "[app][saved_answers][details]") {
  // From inside each of Details' signals of a restore the user is already
  // elsewhere: what was restored does not come over it.
  const SharedAnswer level = answered(saved_pensacola());
  const SharedAnswer waves = answered(saved_buoy());
  const int at = GENERATE(1, 2, 3);
  INFO("at signal " << at);
  Rig rig{hang};
  rig.saved.replace({level, waves});
  rig.time.advance(0ms);
  int seen = 0;
  QObject::connect(&rig.details, &Details::stateChanged, [&] {
    if (++seen == at) {
      rig.selection.select(buoy());
    }
  });
  restore_choice(rig, level->asked().choice);
  REQUIRE(mov::test::drive_until(
      [&] {
        rig.time.advance(0ms);
        const auto* const ready = std::get_if<Ready>(&rig.details.state());
        return seen > at and ready != nullptr and
               station_of(ready->arrival) == view::StationRef{buoy()};
      },
      10s));
  CHECK(shown_answer(rig) == waves);
  CHECK(rig.sent() == 0);
}

// ---- Back to a station of the session ----

TEST_CASE("a station of the session is selected with its saved choice",
          "[app][saved_answers][details]") {
  const view::SavedChoice choice =
      GENERATE(saved_pensacola(hourly_observed, cc::Datum::mhhw),
               saved_buoy(view::NdbcColumn::wave_height), saved_river());
  INFO("choice " << choice.index());
  const SharedAnswer kept = answered(choice);
  const view::StationRef station =
      view::station_of(view::from_saved(kept->asked().choice));
  const bool catalog_first = GENERATE(true, false);
  INFO("catalog first " << catalog_first);
  Rig rig{hang, catalog_first, test_now() + a_year};
  rig.saved.replace({kept});
  rig.select(station);
  REQUIRE(rig.settle());
  CHECK(shown_answer(rig) == kept);
  CHECK(asked_by(rig).choice == kept->asked().choice);
  // Away, and back.
  rig.select(ref<Ndbc>("42040"));
  rig.select(station);
  REQUIRE(rig.settle());
  CHECK(shown_answer(rig) == kept);
  CHECK(rig.sent() <= 1);  // the other buoy's
}

TEST_CASE("a datum picked since the session was opened goes before its own",
          "[app][saved_answers][details]") {
  const SharedAnswer kept =
      answered(saved_pensacola(hourly_observed, cc::Datum::navd88));
  Rig rig{hang};
  rig.layers.install<Coops>(
      layer_of<Coops>(catalog_of<Coops>(catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute", "hourly"],
           "datums_offered": ["MHHW", "MSL", "NAVD88"],
           "datums": {"MHHW": 0.195, "NAVD88": -0.09}}},
{"id": "8735180", "name": "Dauphin Island", "lon": -88.075, "lat": 30.25,
 "coops": {"observed": ["six_minute"],
           "datums_offered": ["MHHW", "MSL", "MLLW"],
           "datums": {"MHHW": 0.18, "MLLW": -0.18}}})"))));
  const auto pick = [&rig](std::string_view datum) {
    rig.select(ref<Coops>("8735180"));
    const mov::app::MenuListModel& menu = *rig.query.datumMenu();
    for (int row = 0; row < menu.count(); ++row) {
      if (menu.data(menu.index(row), mov::app::MenuListModel::LabelRole)
              .toString() ==
          QString::fromUtf8(datum.data(),
                            static_cast<qsizetype>(datum.size()))) {
        rig.query.chooseDatum(
            menu.data(menu.index(row), mov::app::MenuListModel::RowRole)
                .toInt());
        return true;
      }
    }
    return false;
  };
  const auto asked_at_pensacola = [&rig] {
    rig.select(pensacola());
    return asked_by(rig).choice;
  };
  SECTION("not one picked before") {
    REQUIRE(pick("MHHW"));
    rig.saved.replace({kept});
    CHECK(asked_at_pensacola() == kept->asked().choice);
    REQUIRE(rig.settle());
    CHECK(shown_answer(rig) == kept);
  }
  SECTION("picked since") {
    rig.saved.replace({kept});
    REQUIRE(pick("MHHW"));
    CHECK(asked_at_pensacola() ==
          saved_pensacola(hourly_observed, cc::Datum::mhhw));
  }
  SECTION("unless the station does not serve it") {
    rig.saved.replace({kept});
    REQUIRE(pick("MLLW"));
    CHECK(asked_at_pensacola() == kept->asked().choice);
    REQUIRE(rig.settle());
    CHECK(shown_answer(rig) == kept);
  }
}

TEST_CASE("a site's saved series serve every range",
          "[app][saved_answers][details]") {
  const SharedAnswer kept = answered(saved_river());
  Rig rig{hang};
  rig.saved.replace({kept});
  rig.query.chooseRange(0);
  rig.select(river());
  REQUIRE(asked_by(rig).range != kept->parts().range.range());
  CHECK_FALSE(rig.query.seriesPending());
  REQUIRE(mov::test::drive_until([&] { return rig.sent() > 0; }, 10s));
  CHECK_FALSE(rig.fake.log->requests.front().url.toString().contains(
      QStringLiteral("data_type=")));
}

TEST_CASE("Retry asks the network of a site whose series were not known",
          "[app][saved_answers][details]") {
  const SharedAnswer kept = answered(saved_river());
  Rig rig{hang};
  rig.select(river());
  // The session is opened while the site's series are on their way.
  rig.saved.replace({kept});
  rig.details.retry();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.transport->hanging() > 0; }, 10s));
  const auto answer_all = [&](const auto& script) {
    REQUIRE(mov::test::drive_until(
        [&] {
          static_cast<void>(rig.fake.transport->complete_all(script));
          return rig.details.kind() != Details::Kind::Loading;
        },
        10s));
  };
  SECTION("they come") {
    answer_all(answer);
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(shown_answer(rig) == nullptr);
  }
  SECTION("they do not: the saved data are better than none") {
    answer_all(refuse);
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(shown_answer(rig) == kept);
    rig.time.advance(0ms);
    REQUIRE(rig.settle());
    CHECK(shown_answer(rig) == kept);
  }
}
