// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A station's data as the application keeps them (mov/view/saved_answer.hpp)
// and as a session file has them (mov/io/session.hpp): each is the other, for
// every network, and what is computed for display is in neither.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>

#include "details_rig.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/station.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/series_origin.hpp"
#include "mov/view/session.hpp"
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

/// `state` as it is after it was a file.
[[nodiscard]] view::SessionState reopened(const view::SessionState& state) {
  const auto text = io::format_session(view::to_file(state, {}));
  REQUIRE(text.has_value());
  const auto read =
      io::parse_session(std::as_bytes(std::span{*text}), io::ReadContext{});
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  mov::app::ProjectLayerListModel layers;
  const auto ids = layers.reserve_ids<io::session_limits::layers>();
  io::Read<view::SessionState> back = view::from_file(read->value, ids);
  CHECK(back.warnings.empty());
  return std::move(back.value);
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

  const view::SessionState back =
      reopened({.answers = {must(view::KeptAnswer::of(kept))}});
  REQUIRE(back.answers.size() == 1);
  CHECK(*back.answers.front() == *kept);
}

TEST_CASE("a saved answer holds no series that is computed for display",
          "[app][saved_answers]") {
  const auto is_given = [](const view::SeriesInput& input) {
    return input.origin == view::SeriesOrigin{view::FromProvider{}};
  };
  // A model's station shows the speed and direction of its u and v ...
  mov::test::app::DetailsRig rig{mov::test::providers::hang};
  const view::LayerId layer = mov::test::app::add_table(
      rig.projects, mov::test::app::wind_table(), QStringLiteral("run"));
  rig.select(view::ProjectStationRef{.layer = layer, .station = 0});
  REQUIRE(rig.settle());
  const auto* const ready = std::get_if<mov::app::Ready>(&rig.details.state());
  REQUIRE(ready != nullptr);
  CHECK(std::ranges::any_of(ready->shown->series().series,
                            [](const view::ShownSeries& shown) {
                              return view::is_computed(shown.origin());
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
