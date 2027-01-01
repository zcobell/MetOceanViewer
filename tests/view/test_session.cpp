// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What a session saves of the application, and as a file has it
// (mov/view/session.hpp): each is the other, with every layer, station, pair
// and answer; what the format does not allow is made to fit; and what counts as
// a change of the work.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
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
// The array's arguments are named: Clang cannot deduce them of
// a thousand.
constexpr auto fresh =
    []<std::size_t... I>(std::index_sequence<I...> /*rest*/) {
      return std::array<LayerId, io::session_limits::layers>{
          LayerId{7}, LayerId{9}, LayerId{12}, LayerId{13},
          LayerId{20 + static_cast<std::uint32_t>(I)}...};
    }(std::make_index_sequence<io::session_limits::layers - 4>{});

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
/// network.
[[nodiscard]] io::SessionFile full() {
  io::SessionFile file = session_from("io/session/full_before_tide.jsonl");
  REQUIRE(file.work.compare.has_value());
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
  return std::get<view::StationsLayer>(state.layers.at(layer).content).set;
}
[[nodiscard]] view::StationsData& data(view::SessionState& state,
                                       std::size_t layer) {
  return std::get<view::StationsLayer>(state.layers.at(layer).content).data;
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
  REQUIRE(state.layers.size() == 3);
  CHECK(core::to_vector(state.layers |
                        std::views::transform(&view::LayerState::id)) ==
        std::vector{LayerId{7}, LayerId{9}, LayerId{12}});
  // Whatever names a layer names its id.
  const view::ProjectStationRef run{.layer = LayerId{7}, .station = 1};
  const view::StationRef gauge =
      view::ProjectStationRef{.layer = LayerId{9}, .station = 0};
  CHECK(state.pairing.manual.at(run) == gauge);
  CHECK(state.pairing.against_tide == view::RunsAgainstTide{LayerId{7}});
  REQUIRE(state.compare.has_value());
  CHECK(must(must(state.compare).members.at(4)).choice ==
        view::SavedChoice{
            view::ProjectStation{.ref = {.layer = LayerId{9}, .station = 1}}});
  CHECK(must(state.compare).measure ==
        view::Measure{view::ModelMinusObserved{LayerId{7}}});
}

TEST_CASE("everything that Compare can show has its word", "[view][session]") {
  view::SessionState state = state_of(full());
  const view::Measure measure =
      GENERATE(view::Measure{view::SeriesMeasure::observed},
               view::Measure{view::SeriesMeasure::predicted},
               view::Measure{view::SeriesMeasure::residual},
               view::Measure{view::ModelMeasure{LayerId{7}}},
               view::Measure{view::ModelMinusObserved{LayerId{7}}});
  in(state.compare).measure = measure;
  const io::SessionFile file = again(state);
  REQUIRE(io::check_session(file).has_value());
  CHECK(state_of(file) == state);
}

TEST_CASE("what Compare shows of no run is the observations in a file",
          "[view][session]") {
  view::SessionState state = state_of(full());
  // One of observations, one of marks and one that is gone.
  const LayerId no_run = GENERATE(LayerId{9}, LayerId{12}, LayerId{99});
  in(state.compare).measure =
      GENERATE_COPY(view::Measure{view::ModelMeasure{no_run}},
                    view::Measure{view::ModelMinusObserved{no_run}});
  const io::SessionFile file = again(state);
  REQUIRE(io::check_session(file).has_value());
  CHECK(must(file.work.compare).measure ==
        io::SessionMeasure{io::SeriesMeasure::observed});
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
  data(state, 0).kind = GENERATE(std::optional<io::FileType>{},
                                 std::optional{io::FileType::adcirc_netcdf});
  const view::SessionState back = state_of(again(state));
  // Observations have no pair with a gauge, and no word of the tide.
  CHECK(back.layers == state.layers);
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
    auto& site = in(in(state.compare).members.at(2)).choice;
    std::get<view::SavedUsgs>(site).datum_by = by;
    CHECK(state_of(again(state)) == state);
  }
  SECTION("a buoy's column") {
    for (const view::NdbcColumnRow& row : view::ndbc_column_menu) {
      INFO(row.label);
      auto& buoy = in(in(state.compare).members.at(3)).choice;
      std::get<view::NdbcChoice>(buoy).column = row.column;
      CHECK(view::work_of(state_of(again(state))) == view::work_of(state));
    }
  }
}

TEST_CASE("an answer is written without a copy of its series",
          "[view][session]") {
  view::SessionState state = state_of(full());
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
            .table.pointer() == data(state, 0).table.pointer());
  CHECK(std::get<io::SessionMarks>(file.work.layers.at(2).data)
            .marks.pointer()
            .get() ==
        &std::get<view::MarksLayer>(state.layers.at(2).content).data->marks);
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
  state.layers.at(0).name = c.name;
  state.layers.at(0).source = c.name;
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
    state.pairing.manual[own] = view::StationRef{own};
    CHECK_FALSE(manual_of(again(state)).contains(second));
  }
  SECTION("a layer of it is gone") {
    state.layers.erase(state.layers.begin());
    // The gauge's own word, which is of the first layer now.
    CHECK(manual_of(again(state)) ==
          io::ManualPairs{{io::LayerStation{.layer = io::LayerIndex{0},
                                            .station = core::StationIndex{0}},
                           std::nullopt}});
  }
}

TEST_CASE("only a run is compared with the tide in a file", "[view][session]") {
  view::SessionState state = state_of(full());
  state.pairing.against_tide = {LayerId{7}, LayerId{9}, LayerId{99}};
  CHECK(again(state).work.pairing.against_tide ==
        std::set<io::LayerIndex>{io::LayerIndex{0}});
  stations(state, 0).role = view::LayerRole::observations;
  CHECK(again(state).work.pairing.against_tide.empty());
}

TEST_CASE("a comparison without a station is none", "[view][session]") {
  view::SessionState state = state_of(full());
  REQUIRE(in(state.look.compare).highlighted.has_value());
  const bool layer_goes = GENERATE(false, true);
  CAPTURE(layer_goes);
  if (not layer_goes) {
    in(state.compare).members = {};
  } else {
    auto& members = in(state.compare).members;
    const auto of_layer = members.at(4);
    members = {};
    members.at(2) = of_layer;  // the highlighted place
    state.layers.erase(state.layers.begin() + 1);
  }
  const io::SessionFile file = again(state);
  CHECK_FALSE(file.work.compare.has_value());
  CHECK_FALSE(file.view.compare.has_value());
  CHECK(io::check_session(file).has_value());
}

TEST_CASE("the instants of a comparison are of its range or left out",
          "[view][session]") {
  view::SessionState state = state_of(full());
  // "The last hour" cannot have been a day.
  const core::TimeRange was = must(in(state.look.compare).at);
  in(state.look.compare).at =
      core::TimeRange::make(was.begin(), was.end() + std::chrono::hours{23})
          .value();
  const io::SessionFile file = again(state);
  REQUIRE(file.work.compare.has_value());
  CHECK(must(file.work.compare).range == must(state.compare).range);
  CHECK_FALSE(must(file.view.compare).at.has_value());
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
    CHECK(std::get<view::StationsLayer>(read.value.layers.at(0).content)
              .set.color == view::LayerColor{must(view::PaletteSlot::make(0))});
  }
  SECTION("a buoy's column that the menu does not have") {
    constexpr core::Quantity unlisted = core::Quantity::salinity;
    const auto buoy = in(in(file.work.compare).members.at(3)).station;
    io::NdbcStation other = std::get<io::NdbcStation>(buoy);
    other.column = unlisted;
    in(in(file.work.compare).members.at(3)).station = other;
    file.view.selected = io::StationPick{other};
    file.answers.at(2).station = other;
    REQUIRE(io::check_session(file).has_value());
    const auto read = view::from_file(file, fresh);
    // Once, wherever the file has it.
    CHECK(read.warnings == std::vector{io::Warning{
                               .code = io::WarningCode::newer_content_ignored,
                               .subject = std::string{other.id.value()}}});
    const view::SavedChoice usual{
        view::NdbcChoice{.station = other.id, .column = std::nullopt}};
    CHECK(must(must(read.value.compare).members.at(3)).choice == usual);
    // Its data are of a question that this version cannot ask.
    CHECK(read.value.answers.size() == file.answers.size() - 1);
  }
  SECTION("a run in Compare that is none") {
    in(file.work.compare).measure =
        io::ModelMinusObserved{.layer = io::LayerIndex{1}};
    REQUIRE(io::check_session(file).has_value());
    const auto read = view::from_file(file, fresh);
    CHECK(read.warnings ==
          std::vector{
              io::Warning{.code = io::WarningCode::session_measure_replaced}});
    CHECK(must(read.value.compare).measure ==
          view::Measure{view::SeriesMeasure::observed});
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
  REQUIRE(view::work_of(state) == view::work_of(before));
  using Change = void (*)(view::SessionState&);
  SECTION("work") {
    const Change change = GENERATE(
        Change{[](view::SessionState& s) { s.layers.pop_back(); }},
        Change{[](view::SessionState& s) { s.layers.at(0).name = "b"; }},
        Change{[](view::SessionState& s) { s.layers.at(0).shown = false; }},
        Change{[](view::SessionState& s) {
          stations(s, 0).line = view::LineStyle::dotted;
        }},
        Change{[](view::SessionState& s) {
          std::get<view::MarksLayer>(s.layers.at(2).content).set.plot.band =
              std::nullopt;
        }},
        Change{[](view::SessionState& s) { s.types["ndbc.buoy"] = false; }},
        Change{[](view::SessionState& s) {
          s.pairing.tolerance = view::PairingTolerance::make(5);
        }},
        Change{[](view::SessionState& s) { s.pairing.against_tide.clear(); }},
        Change{[](view::SessionState& s) { s.compare.reset(); }},
        Change{[](view::SessionState& s) {
          s.compare.value().range = view::default_range;
        }},
        Change{[](view::SessionState& s) {
          s.compare.value().members.at(0).value().shown = false;
        }});
    change(state);
    CHECK_FALSE(view::work_of(state) == view::work_of(before));
  }
  SECTION("look") {
    state.look = {};
    CHECK(view::work_of(state) == view::work_of(before));
  }
}

TEST_CASE("a session is worth keeping with a layer or a compared station",
          "[view][session]") {
  view::SessionWork work = view::work_of(state_of(full()));
  CHECK(view::is_worth_keeping(work));
  work.layers.clear();
  CHECK(view::is_worth_keeping(work));
  work.compare.reset();
  // Types that were switched, and a tolerance, are settings of nothing.
  CHECK_FALSE(view::is_worth_keeping(work));
  CHECK_FALSE(view::is_worth_keeping({}));
}

TEST_CASE("a range is as long as the file has it", "[view][session]") {
  const core::QueryRange years =
      core::Latest{must(core::WindowSpan::make(std::chrono::days{3650}))};
  io::SessionFile file = full();
  file.view.range = years;
  in(file.work.compare).range = years;
  in(file.view.compare).at = std::nullopt;
  const view::SessionState state = state_of(file);
  CHECK(state.look.range == years);
  CHECK(must(state.compare).range == years);
  CHECK(again(state) == file);
}
