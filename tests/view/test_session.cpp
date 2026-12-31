// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What a session saves of the application, and as a file has it
// (mov/view/session.hpp): each is the other, with every layer, station, pair
// and answer; what the format does not allow is made to fit; and what counts as
// a change of the work.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/line_style.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/hwm_content.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/session.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace limits = mov::io::session_limits;
namespace view = mov::view;
using mov::test::must;
using view::LayerId;

/// The ids that the layers of a file get: neither from 0 nor in a row.
const std::vector<LayerId> fresh{LayerId{7}, LayerId{9}, LayerId{12},
                                 LayerId{13}};

[[nodiscard]] io::SessionFile session_from(std::string_view fixture) {
  auto read = io::read_session(mov::test::fixture(fixture), io::ReadContext{});
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  return std::move(read->value);
}
/// What `value` has, to be changed.
template <class T>
[[nodiscard]] T& in(std::optional<T>& value) {
  if (not value) {
    throw std::logic_error{"nothing there"};
  }
  return *value;
}

/// A session with a layer of each kind, each setting and an answer of each
/// network. What it compares is observations: runs are not compared yet.
[[nodiscard]] io::SessionFile full() {
  io::SessionFile file = session_from("io/session/full_before_tide.jsonl");
  REQUIRE(file.work.compare.has_value());
  in(file.work.compare).measure = io::SeriesMeasure::residual;
  file.work.pairing.against_tide = {io::LayerIndex{0}};
  return file;
}

[[nodiscard]] view::SessionImprint imprint_of(const io::SessionFile& file) {
  return {.application = file.application,
          .saved = file.saved,
          .display = file.display};
}
[[nodiscard]] io::SessionFile again(const view::SessionState& state) {
  return view::to_file(state, imprint_of(full()));
}
[[nodiscard]] view::SessionState state_of(const io::SessionFile& file) {
  auto read = view::from_file(file, fresh);
  CHECK(read.warnings.empty());
  return std::move(read.value);
}

[[nodiscard]] view::StationSettings& stations(view::SessionState& state,
                                              std::size_t layer) {
  return std::get<view::StationSettings>(state.work.layers.at(layer).settings);
}

}  // namespace

TEST_CASE("a session is itself after it was in the application",
          "[view][session]") {
  const io::SessionFile file =
      GENERATE(full(), session_from("io/session/smallest.jsonl"));
  const io::Read<view::SessionState> state = view::from_file(file, fresh);
  CHECK(state.warnings.empty());

  const io::SessionFile back = view::to_file(state.value, imprint_of(file));
  CHECK(back == file);
  REQUIRE(io::check_session(back).has_value());
  // And so is what the application has of it.
  CHECK(state_of(back) == state.value);
}

TEST_CASE("a session's layers have the ids that they are given",
          "[view][session]") {
  const view::SessionState state = state_of(full());
  REQUIRE(state.work.layers.size() == 3);
  CHECK(core::to_vector(state.work.layers |
                        std::views::transform(&view::LayerWork::id)) ==
        std::vector{LayerId{7}, LayerId{9}, LayerId{12}});
  // Whatever names a layer names its id.
  const view::ProjectStationRef run{.layer = LayerId{7}, .station = 1};
  const view::StationRef gauge =
      view::ProjectStationRef{.layer = LayerId{9}, .station = 0};
  CHECK(state.work.pairing.manual.at(run) == gauge);
  CHECK(state.work.pairing.against_tide == view::RunsAgainstTide{LayerId{7}});
  REQUIRE(state.work.compare.has_value());
  CHECK(must(must(state.work.compare).members.at(4)).choice ==
        view::SavedChoice{
            view::ProjectStation{.ref = {.layer = LayerId{9}, .station = 1}}});
}

TEST_CASE("every setting of a layer of stations is in its file",
          "[view][session]") {
  view::SessionState state = state_of(full());
  view::StationSettings& run = stations(state, 0);
  run.role = GENERATE(view::LayerRole::model, view::LayerRole::observations);
  run.color = GENERATE_COPY(
      view::LayerColor{must(view::PaletteSlot::make(7))},
      view::LayerColor{view::OwnColor{.red = 0, .green = 128, .blue = 255}});
  run.line = GENERATE(view::LineStyle::solid, view::LineStyle::long_dashes,
                      view::LineStyle::dotted);
  std::get<view::StationsData>(state.data.at(0)).kind =
      GENERATE(std::optional<io::FileType>{},
               std::optional{io::FileType::adcirc_netcdf});
  const view::SessionState back = state_of(again(state));
  // Observations have no pair with a gauge, and no word of the tide.
  CHECK(back.work.layers == state.work.layers);
  CHECK(back.data == state.data);
}

TEST_CASE("every datum's chooser and every buoy's column has its word",
          "[view][session]") {
  view::SessionState state = state_of(full());
  SECTION("who chose a datum") {
    const view::DatumBy by =
        GENERATE(view::DatumBy::by_default, view::DatumBy::follows_run,
                 view::DatumBy::user);
    in(std::get<view::SavedCoops>(
           std::get<view::SavedChoice>(in(state.look.selected)))
           .wish)
        .datum_by = by;
    auto& site = in(in(state.work.compare).members.at(2)).choice;
    std::get<view::SavedUsgs>(site).datum_by = by;
    CHECK(state_of(again(state)) == state);
  }
  SECTION("a buoy's column") {
    for (const view::NdbcColumnRow& row : view::ndbc_column_menu) {
      INFO(row.label);
      auto& buoy = in(in(state.work.compare).members.at(3)).choice;
      std::get<view::NdbcChoice>(buoy).column = row.column;
      CHECK(state_of(again(state)).work == state.work);
    }
  }
}

TEST_CASE("an answer is written without a copy of its series",
          "[view][session]") {
  const view::SessionState state = state_of(full());
  const io::SessionFile file = again(state);
  REQUIRE(file.answers.size() == 3);
  for (const auto& [answer, written] :
       std::views::zip(state.answers, file.answers)) {
    for (const auto& [input, series] :
         std::views::zip(answer->parts().inputs, written.series)) {
      CHECK(series.series.pointer().get() == &input.series);
    }
  }
  // Nor of a table or of marks.
  CHECK(std::get<io::SessionStations>(file.work.layers.at(0).data)
            .table.pointer() ==
        std::get<view::StationsData>(state.data.at(0)).table.pointer());
  CHECK(std::get<io::SessionMarks>(file.work.layers.at(2).data)
            .marks.pointer()
            .get() ==
        &std::get<core::Shared<view::HwmContent>>(state.data.at(2))->marks);
}

// ---- what the format does not allow
// ------------------------------------------

TEST_CASE("the name of a layer and of its file are made to fit",
          "[view][session]") {
  struct Case {
    std::string name;
    std::string written;
    std::string as_file;
  };
  const std::string cent{"\xC2\xA2"};
  const std::string long_name(limits::string_bytes - 1, 'n');
  const Case c = GENERATE_COPY(
      Case{"Ike \xC3\xA9", "Ike \xC3\xA9", "Ike \xC3\xA9"}, Case{"", "", ""},
      Case{R"(..\C:/run)", R"(..\C:/run)", ".._C:_run"},
      Case{"a\xFF" + std::string(1, '\0') + "b",
           "a\xEF\xBF\xBD\xEF\xBF\xBD"
           "b",
           "a\xEF\xBF\xBD\xEF\xBF\xBD"
           "b"},
      // Not in the middle of a character.
      Case{long_name + cent, long_name, long_name});
  view::SessionState state = state_of(full());
  state.work.layers.at(0).name = c.name;
  state.work.layers.at(0).source = c.name;
  const io::SessionFile file = again(state);
  CHECK(file.work.layers.at(0).name.view() == c.written);
  CHECK(file.work.layers.at(0).source.view() == c.as_file);
  CHECK(io::check_session(file).has_value());
}

TEST_CASE("a pair that no file can have is left out", "[view][session]") {
  view::SessionState state = state_of(full());
  const auto manual_of = [](const io::SessionFile& file) {
    REQUIRE(io::check_session(file).has_value());
    return file.work.pairing.manual;
  };
  const io::ManualPairs all = manual_of(again(state));
  REQUIRE(all.size() == 3);
  const io::LayerStation second{.layer = io::LayerIndex{0},
                                .station = core::StationIndex{1}};
  REQUIRE(all.contains(second));

  SECTION("its partner is of a layer that is a run now") {
    stations(state, 1).role = view::LayerRole::model;
    io::ManualPairs rest = all;
    rest.erase(second);
    CHECK(manual_of(again(state)) == rest);
  }
  SECTION("its partner is itself") {
    stations(state, 0).role = view::LayerRole::observations;
    const view::ProjectStationRef own{.layer = LayerId{7}, .station = 1};
    state.work.pairing.manual[own] = view::StationRef{own};
    CHECK_FALSE(manual_of(again(state)).contains(second));
  }
  SECTION("a layer of it is gone") {
    state.work.layers.erase(state.work.layers.begin());
    state.data.erase(state.data.begin());
    // The gauge's own word, which is of the first layer now.
    CHECK(manual_of(again(state)) ==
          io::ManualPairs{{io::LayerStation{.layer = io::LayerIndex{0},
                                            .station = core::StationIndex{0}},
                           std::nullopt}});
  }
}

TEST_CASE("only a run is compared with the tide in a file", "[view][session]") {
  view::SessionState state = state_of(full());
  state.work.pairing.against_tide = {LayerId{7}, LayerId{9}, LayerId{99}};
  CHECK(again(state).work.pairing.against_tide ==
        std::set<io::LayerIndex>{io::LayerIndex{0}});
  stations(state, 0).role = view::LayerRole::observations;
  CHECK(again(state).work.pairing.against_tide.empty());
}

TEST_CASE("a comparison without a station is none", "[view][session]") {
  view::SessionState state = state_of(full());
  REQUIRE(state.look.highlighted.has_value());
  const bool layer_goes = GENERATE(false, true);
  CAPTURE(layer_goes);
  if (not layer_goes) {
    in(state.work.compare).members = {};
  } else {
    auto& members = in(state.work.compare).members;
    const auto of_layer = members.at(4);
    members = {};
    members.at(2) = of_layer;  // the highlighted place
    state.work.layers.erase(state.work.layers.begin() + 1);
    state.data.erase(state.data.begin() + 1);
  }
  const io::SessionFile file = again(state);
  CHECK_FALSE(file.work.compare.has_value());
  CHECK_FALSE(file.view.highlighted.has_value());
  CHECK(io::check_session(file).has_value());
}

TEST_CASE("the instants of a comparison are of its range or left out",
          "[view][session]") {
  view::SessionState state = state_of(full());
  // "The last hour" cannot have been a day.
  const core::TimeRange was = must(state.look.compared_at);
  state.look.compared_at =
      core::TimeRange::make(was.begin(), was.end() + std::chrono::hours{23})
          .value();
  const io::SessionFile file = again(state);
  REQUIRE(file.work.compare.has_value());
  CHECK(must(file.work.compare).range ==
        io::CompareRange{must(state.work.compare).range});
  CHECK(io::check_session(file).has_value());
}

// ---- what a file has and this version does not
// -------------------------------

TEST_CASE("what is shown otherwise than the file has it is told",
          "[view][session]") {
  io::SessionFile file = full();
  SECTION("a color that the palette does not have") {
    std::get<io::SessionStations>(file.work.layers.at(0).data).color =
        io::PaletteColor{.slot = 200};
    const auto read = view::from_file(file, fresh);
    CHECK(read.warnings == std::vector{io::Warning{
                               .code = io::WarningCode::newer_content_ignored,
                               .subject = "Ike, run 3"}});
    CHECK(std::get<view::StationSettings>(read.value.work.layers.at(0).settings)
              .color == view::LayerColor{must(view::PaletteSlot::make(0))});
  }
  SECTION("a run that is compared") {
    in(file.work.compare).measure =
        io::ModelMinusObserved{.layer = io::LayerIndex{0}};
    const auto read = view::from_file(file, fresh);
    CHECK(read.warnings ==
          std::vector{
              io::Warning{.code = io::WarningCode::session_measure_replaced}});
    CHECK(must(read.value.work.compare).measure == view::Measure::observed);
  }
}

TEST_CASE("a zoom that no map has is the nearest", "[view][session]") {
  io::SessionFile file = full();
  const auto [zoom, shown] =
      GENERATE(std::pair{-3.0, 0.0},
               std::pair{99.0, view::CameraPosition::max_zoom_level});
  file.view.camera.zoom = zoom;
  const auto camera = state_of(file).look.camera;
  CHECK(camera.zoom_level() == shown);
  CHECK(camera.center() == file.view.camera.center);
}

TEST_CASE("a session without Details' range has the usual one",
          "[view][session]") {
  io::SessionFile file = full();
  file.view.range = std::nullopt;
  CHECK(state_of(file).look.range == view::default_range);
}

// ---- what a change is
// --------------------------------------------------------

TEST_CASE("what the user makes is a change, and where they look is none",
          "[view][session]") {
  const view::SessionState before = state_of(full());
  view::SessionState state = before;
  REQUIRE(state.work == before.work);
  using Change = void (*)(view::SessionState&);
  SECTION("work") {
    const Change change = GENERATE(
        Change{[](view::SessionState& s) { s.work.layers.pop_back(); }},
        Change{[](view::SessionState& s) { s.work.layers.at(0).name = "b"; }},
        Change{
            [](view::SessionState& s) { s.work.layers.at(0).shown = false; }},
        Change{[](view::SessionState& s) {
          stations(s, 0).line = view::LineStyle::dotted;
        }},
        Change{[](view::SessionState& s) {
          std::get<view::MarksSettings>(s.work.layers.at(2).settings)
              .plot.band = std::nullopt;
        }},
        Change{
            [](view::SessionState& s) { s.work.types["ndbc.buoy"] = false; }},
        Change{[](view::SessionState& s) {
          s.work.pairing.tolerance =
              core::Length::in(5.0, core::LengthUnit::meter);
        }},
        Change{
            [](view::SessionState& s) { s.work.pairing.against_tide.clear(); }},
        Change{[](view::SessionState& s) { s.work.compare.reset(); }},
        Change{[](view::SessionState& s) {
          s.work.compare.value().range = view::default_range;
        }},
        Change{[](view::SessionState& s) {
          s.work.compare.value().members.at(0).value().shown = false;
        }});
    change(state);
    CHECK_FALSE(state.work == before.work);
  }
  SECTION("look") {
    state.look = {};
    CHECK(state.work == before.work);
  }
}

TEST_CASE("a session is worth keeping with a layer or a compared station",
          "[view][session]") {
  view::SessionWork work = state_of(full()).work;
  CHECK(view::is_worth_keeping(work));
  work.layers.clear();
  CHECK(view::is_worth_keeping(work));
  work.compare.reset();
  // Types that were switched, and a tolerance, are settings of nothing.
  CHECK_FALSE(view::is_worth_keeping(work));
  CHECK_FALSE(view::is_worth_keeping({}));
}

TEST_CASE("a long range is taken from a file only with an answer over it",
          "[view][session]") {
  const auto days = [](int n) {
    return core::QueryRange{
        core::Latest{core::WindowSpan::make(std::chrono::days{n}).value()}};
  };
  io::SessionFile file = full();
  REQUIRE(file.work.compare.has_value());
  SECTION("a year") {
    file.view.range = days(366);
    in(file.work.compare).range = days(366);
    const auto read = view::from_file(file, fresh);
    CHECK(read.warnings.empty());
    CHECK(read.value.look.range == days(366));
    CHECK(must(read.value.work.compare).range == days(366));
  }
  SECTION("more, and nothing over it") {
    file.view.range = days(367);
    in(file.work.compare).range = days(367);
    const auto read = view::from_file(file, fresh);
    CHECK(
        read.warnings ==
        std::vector{io::Warning{.code = io::WarningCode::session_range_replaced,
                                .subject = "view"},
                    io::Warning{.code = io::WarningCode::session_range_replaced,
                                .subject = "compare"}});
    CHECK(read.value.look.range == view::default_range);
    CHECK(must(read.value.work.compare).range == view::default_range);
  }
  SECTION("more, which a network answered") {
    const core::TimeRange was = file.answers.at(0).range.at();
    const auto years = core::TimeRange::make(
                           was.begin(), was.begin() + std::chrono::days{1000})
                           .value();
    file.answers.at(0).range =
        core::ResolvedRange::make(days(1000), years).value();
    file.view.range = days(1000);
    const auto read = view::from_file(file, fresh);
    CHECK(read.warnings.empty());
    CHECK(read.value.look.range == days(1000));
  }
}
