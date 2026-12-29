// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A station's data as the application keeps them (mov/view/saved_answer.hpp)
// and as a session file has them (mov/io/session.hpp;
// docs/phase6-design.md sections 5 and 6.3): each is the other, for every
// network, and what is computed for display is in neither.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <ranges>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "details_rig.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "saved_answer_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using mov::app::SharedAnswer;
using mov::test::must;
using mov::test::app::answered;
using mov::test::app::saved_buoy;
using mov::test::app::saved_pensacola;
using mov::test::app::saved_river;

// ---- One as the other. A switch without a default: a new enumerator or a new
// network does not compile until it is here. ----

[[nodiscard]] io::DatumPickedBy to_file(view::DatumBy by) {
  switch (by) {
    case view::DatumBy::by_default:
      return io::DatumPickedBy::by_default;
    case view::DatumBy::follows_run:
      return io::DatumPickedBy::follows_run;
    case view::DatumBy::user:
      return io::DatumPickedBy::user;
  }
  std::unreachable();
}
[[nodiscard]] view::DatumBy from_file(io::DatumPickedBy by) {
  switch (by) {
    case io::DatumPickedBy::by_default:
      return view::DatumBy::by_default;
    case io::DatumPickedBy::follows_run:
      return view::DatumBy::follows_run;
    case io::DatumPickedBy::user:
      return view::DatumBy::user;
  }
  std::unreachable();
}
[[nodiscard]] io::AnswerRole to_file(view::InputRole role) {
  switch (role) {
    case view::InputRole::observed:
      return io::AnswerRole::observed;
    case view::InputRole::predicted:
      return io::AnswerRole::predicted;
    case view::InputRole::other:
      return io::AnswerRole::other;
  }
  std::unreachable();
}
[[nodiscard]] view::InputRole from_file(io::AnswerRole role) {
  switch (role) {
    case io::AnswerRole::observed:
      return view::InputRole::observed;
    case io::AnswerRole::predicted:
      return view::InputRole::predicted;
    case io::AnswerRole::other:
      return view::InputRole::other;
  }
  std::unreachable();
}

[[nodiscard]] io::AnsweredStation to_file(const view::AnsweredChoice& choice) {
  return std::visit(
      core::Overloaded{
          [](const view::CoopsAnswer& c) -> io::AnsweredStation {
            return io::CoopsAnswer{
                .id = c.station,
                .pick = {.product = c.wish.product,
                         .datum = c.wish.datum,
                         .datum_by = to_file(c.wish.datum_by)}};
          },
          [](const view::UsgsAnswer& c) -> io::AnsweredStation {
            return io::UsgsAnswer{
                .id = c.station, .series = c.series, .site = c.site.series()};
          },
          [](const view::NdbcChoice& c) -> io::AnsweredStation {
            return io::NdbcStation{
                .id = c.station,
                .column = c.column.transform([](view::NdbcColumn column) {
                  return must(view::row_of(view::ndbc_column_menu, column,
                                           &view::NdbcColumnRow::column)
                                  .transform([](std::size_t row) {
                                    return view::ndbc_column_menu[row].quantity;
                                  }));
                })};
          }},
      choice);
}
[[nodiscard]] view::AnsweredChoice from_file(
    const io::AnsweredStation& station) {
  return std::visit(
      core::Overloaded{
          [](const io::CoopsAnswer& s) -> view::AnsweredChoice {
            return view::CoopsAnswer{
                .station = s.id,
                .wish = {.product = s.pick.product,
                         .datum = s.pick.datum,
                         .datum_by = from_file(s.pick.datum_by)}};
          },
          [](const io::UsgsAnswer& s) -> view::AnsweredChoice {
            return view::UsgsAnswer{.station = s.id,
                                    .series = s.series,
                                    .site = core::usgs::SiteSeries{s.site}};
          },
          [](const io::NdbcStation& s) -> view::AnsweredChoice {
            // The file can name any quantity; the menu has the buoys'.
            return view::NdbcChoice{
                .station = s.id,
                .column = s.column.and_then([](core::Quantity quantity) {
                  return view::row_of(view::ndbc_column_menu, quantity,
                                      &view::NdbcColumnRow::quantity)
                      .transform([](std::size_t row) {
                        return view::ndbc_column_menu[row].column;
                      });
                })};
          }},
      station);
}

[[nodiscard]] io::SessionAnswer to_file(const view::SavedAnswer& answer) {
  const view::SavedAnswerParts& parts = answer.parts();
  return {.range = parts.range,
          .station = to_file(parts.choice),
          .fetched = parts.fetched,
          .name = parts.name,
          .location = parts.location,
          .series = core::to_vector(
              parts.inputs |
              std::views::transform([](const view::SeriesInput& input) {
                return io::AnswerSeries{.role = to_file(input.role),
                                        .series = core::Shared{input.series}};
              }))};
}
[[nodiscard]] view::SavedAnswer from_file(const io::SessionAnswer& answer) {
  return view::SavedAnswer{
      {.range = answer.range,
       .choice = from_file(answer.station),
       .fetched = answer.fetched,
       .name = answer.name,
       .location = answer.location,
       .inputs = core::to_vector(
           answer.series |
           std::views::transform([](const io::AnswerSeries& series) {
             return view::SeriesInput{.series = *series.series,
                                      .role = from_file(series.role)};
           }))}};
}

[[nodiscard]] io::SessionFile session_from(std::string_view fixture) {
  auto read = io::read_session(mov::test::fixture(fixture), io::ReadContext{});
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  return std::move(read->value);
}

}  // namespace

TEST_CASE("what each network answered is written and read back as it was",
          "[app][saved_answers][session]") {
  namespace cc = core::coops;
  const view::SavedChoice choice = GENERATE(
      saved_pensacola(cc::ObservedVsPredicted{}, cc::Datum::mllw),
      saved_pensacola(cc::ObservedLevel{.series = cc::Observed::hourly}),
      saved_buoy(view::NdbcColumn::wave_height), saved_buoy(), saved_river());
  INFO("choice " << choice.index());
  const SharedAnswer kept = answered(choice);
  REQUIRE_FALSE(kept->parts().inputs.empty());

  const io::SessionAnswer written = to_file(*kept);
  CHECK(from_file(written) == *kept);
  // The file holds it too.
  io::SessionFile session = session_from("io/session/smallest.jsonl");
  session.answers = {written};
  REQUIRE(io::check_session(session).has_value());
  const auto text = io::format_session(session);
  REQUIRE(text.has_value());
  const auto read =
      io::parse_session(std::as_bytes(std::span{*text}), io::ReadContext{});
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  REQUIRE(read->value.answers.size() == 1);
  CHECK(from_file(read->value.answers.front()) == *kept);
}

TEST_CASE("the answers of a session file are kept as they are",
          "[app][saved_answers][session]") {
  const io::SessionFile session = session_from("io/session/full.jsonl");
  std::vector<std::size_t> networks;
  for (const io::SessionAnswer& answer : session.answers) {
    INFO("network " << answer.station.index());
    CHECK(to_file(from_file(answer)) == answer);
    networks.push_back(answer.station.index());
  }
  // Every one of them.
  std::ranges::sort(networks);
  CHECK(networks == std::vector<std::size_t>{0, 1, 2});
  STATIC_REQUIRE(std::variant_size_v<io::AnsweredStation> == 3);
  STATIC_REQUIRE(std::variant_size_v<view::AnsweredChoice> == 3);
}

TEST_CASE("every column of a buoy has its name in a session",
          "[app][saved_answers][session]") {
  for (const view::NdbcColumnRow& row : view::ndbc_column_menu) {
    INFO(row.label);
    const view::AnsweredChoice choice = view::NdbcChoice{
        .station = mov::test::providers::station<core::provider::Ndbc>("41002"),
        .column = row.column};
    CHECK(from_file(to_file(choice)) == choice);
  }
}

TEST_CASE("a saved answer holds no series that is computed for display",
          "[app][saved_answers]") {
  const auto is_given = [](const view::SeriesInput& input) {
    return input.origin == view::SeriesOrigin::given;
  };
  // A model's station shows the speed and direction of its u and v ...
  mov::test::app::DetailsRig rig{mov::test::providers::hang};
  const view::LayerId layer = rig.projects.reserve_id();
  auto run = mov::app::build_project_layer(layer, QStringLiteral("run"),
                                           io::FileType::station_netcdf,
                                           mov::test::app::wind_table());
  REQUIRE(run.has_value());
  rig.projects.add(layer, *std::move(run));
  rig.select(view::ProjectStationRef{.layer = layer, .station = 0});
  REQUIRE(rig.settle());
  const auto* const ready = std::get_if<mov::app::Ready>(&rig.details.state());
  REQUIRE(ready != nullptr);
  CHECK(std::ranges::any_of(
      ready->shown->series().series, [](const view::ShownSeries& shown) {
        return shown.origin() == view::SeriesOrigin::components;
      }));
  // ... and is no answer: its arrival is not a fetch's, which alone is kept,
  // and its choice is none that a network answers.
  CHECK_FALSE(std::holds_alternative<mov::app::FetchedArrival>(ready->arrival));
  CHECK_FALSE(view::answered_choice(rig.query.request().station).has_value());
  STATIC_REQUIRE_FALSE(std::is_invocable_v<decltype(&mov::app::saved_answer),
                                           const mov::app::ProjectArrival&,
                                           core::StationText, core::Location>);
  // What the networks sent is kept as they sent it, a buoy's wind too.
  for (const view::SavedChoice& choice :
       {saved_pensacola(), saved_buoy(view::NdbcColumn::wind_speed),
        saved_river()}) {
    INFO("choice " << choice.index());
    const SharedAnswer kept = answered(choice);
    CHECK(std::ranges::all_of(kept->parts().inputs, is_given));
  }
}
