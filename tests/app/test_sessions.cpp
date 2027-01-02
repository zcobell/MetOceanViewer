// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A session saved, opened and started anew over all of the application's
// view-models: what is in the file is what is shown again, and until all of a
// file has been read nothing has changed.

#include <QtCore/qnamespace.h>

#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <new>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "hwm_fixtures.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/compare.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/hwm_breaks.hpp"
#include "mov/app/hwm_classes_form.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/session_parts.hpp"
#include "mov/app/sessions.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/shift_form.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/session.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/file_text.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/test/time_range_strings.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing_tolerance.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/session.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "session_rig.hpp"

namespace {

namespace app = mov::app;
namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using app::Sessions;
using mov::test::must;
using namespace mov::test::app;
using namespace std::chrono_literals;
using Lines = std::vector<std::string>;

using Rig = SessionRig;

/// run_table() with a station whose name is longer than a file takes.
[[nodiscard]] std::shared_ptr<const core::StationTable> table_no_file_holds() {
  const auto run = run_table();
  std::vector<core::StationRow> rows;
  std::vector<core::TimeAxis> axes{core::TimeAxis{test_now()}};
  rows.push_back(
      {.station = {.id = core::StationKey::make("1").value(),
                   .name = core::StationText::make(
                               std::string(io::session_limits::string_bytes + 1,
                                           'n'))
                               .value(),
                   .location =
                       core::Location::make({.lat = 30, .lon = -88}).value(),
                   .native = std::nullopt,
                   .source = std::nullopt},
       .axis = 0});
  auto table = core::StationTable::make(
      {{.meta = run->schema().front(),
        .per_station = {core::Column{core::finite_or_missing(1.0)}}}},
      std::move(axes), std::move(rows));
  REQUIRE(table.has_value());
  return std::make_shared<const core::StationTable>(*std::move(table));
}

[[nodiscard]] io::SessionFile file_at(const std::filesystem::path& path) {
  auto read = io::read_session(path, {});
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  return std::move(read->value);
}

/// `state` of `rig` that a user would miss.
struct Seen {
  /// By id too: the same file opened again gives the same names.
  std::vector<std::pair<view::LayerId, QString>> layers;
  std::optional<view::Selected> selected;
  std::size_t compared;
  app::SessionFileState file;
  friend bool operator==(const Seen&, const Seen&) = default;
};
[[nodiscard]] Seen seen(const Rig& rig) {
  Seen out{.layers = {},
           .selected = rig.state->selection()->current(),
           .compared = static_cast<std::size_t>(std::ranges::count_if(
               rig.state->compare().set().members(),
               [](const auto& member) { return member.has_value(); })),
           .file = rig.sessions->file()};
  std::ranges::transform(rig.state->projectLayers()->layers(),
                         std::back_inserter(out.layers),
                         [](const app::ProjectLayer& layer) {
                           return std::pair{layer.id, layer.name};
                         });
  return out;
}

}  // namespace

TEST_CASE("a session that is opened is the one that was saved",
          "[app][sessions]") {
  Rig rig;
  const auto first = rig.files / "ivan.movs";
  const auto second = rig.files / "again.movs";
  rig.fill();
  REQUIRE(rig.save(first));
  const io::SessionFile saved = file_at(first);
  CHECK(saved.work.layers.size() == 2);
  // The gauge's twice: beside the run in the run's datum, and compared in its
  // own.
  CHECK(saved.answers.size() == 3);
  CHECK(rig.told("Saved ivan.movs"));

  const bool after_a_new_one = GENERATE(true, false);
  CAPTURE(after_a_new_one);
  if (after_a_new_one) {
    REQUIRE(rig.sessions->start_new());
    CHECK(rig.state->projectLayers()->count() == 0);
    CHECK_FALSE(rig.state->selection()->active());
    CHECK(rig.state->comparePanel()->count() == 0);
    CHECK_FALSE(rig.state->comparePanel()->canUndoClear());
    CHECK_FALSE(rig.state->comparePanel()->comparing());
    CHECK_FALSE(rig.sessions->has_file());
    CHECK_FALSE(rig.sessions->changed());
    REQUIRE(rig.settle());
  }

  const std::size_t sent = rig.sent();
  rig.open(first);
  CHECK(rig.told("Opened ivan.movs"));
  CHECK(rig.sessions->file() ==
        app::SessionFileState{app::SavedIn{.path = first}});
  CHECK_FALSE(rig.sessions->changed());
  CHECK(rig.state->projectLayers()->nameOf(app::LayerKey{
            rig.state->projectLayers()->layers()[0].id}) == "Ivan, run 3");
  CHECK(rig.state->comparePanel()->comparing());
  CHECK(rig.state->details()->has_chart());
  // Every answer is the file's: no network is asked.
  CHECK(rig.sent() == sent);

  REQUIRE(rig.save(second));
  CHECK(file_at(second) == saved);
}

TEST_CASE("what Compare shows of a run comes back with its session",
          "[app][sessions][compare_runs]") {
  Rig rig;
  const auto path = rig.files / "runs.movs";
  const auto second = rig.files / "again.movs";
  rig.fill();
  app::ComparePanel& panel = *rig.state->comparePanel();
  const auto states = [&panel] {
    return core::to_vector(
        std::views::iota(0, panel.count()) |
        std::views::transform([&panel](int row) {
          return panel.data(panel.index(row), app::ComparePanel::StateTextRole)
              .toString()
              .toStdString();
        }));
  };
  // Residual, and both of the run.
  const int index = GENERATE(2, 3, 4);
  CAPTURE(index);
  panel.setMeasureIndex(index);
  REQUIRE(rig.turn());
  REQUIRE(pool_is_idle());
  REQUIRE(rig.settle());
  const Lines shown = states();
  REQUIRE(rig.save(path));
  const io::SessionFile saved = file_at(path);

  const bool after_a_new_one = GENERATE(true, false);
  CAPTURE(after_a_new_one);
  if (after_a_new_one) {
    REQUIRE(rig.sessions->start_new());
    CHECK(rig.state->compare().measure() ==
          view::Measure{view::SeriesMeasure::observed});
    REQUIRE(rig.settle());
  }
  const std::size_t sent = rig.sent();
  rig.open(path);
  // Of the run by the name that it has now.
  const view::LayerId run = rig.state->projectLayers()->layers()[0].id;
  CHECK(panel.measureIndex() == index);
  const view::Measure& now = rig.state->compare().measure();
  CHECK(view::run_of(now) ==
        (index > 2 ? std::optional{run} : std::optional<view::LayerId>{}));
  CHECK_FALSE(rig.sessions->changed());
  CHECK(mov::test::drive_until(
      [&] {
        rig.time.advance(0ms);
        return states() == shown;
      },
      30s));
  CHECK(rig.sent() == sent);
  REQUIRE(rig.save(second));
  CHECK(file_at(second) == saved);
}

TEST_CASE("a file that compares no run shows the observations",
          "[app][sessions][compare_runs]") {
  Rig rig;
  const auto path = rig.files / "runs.movs";
  const auto other = rig.files / "other.movs";
  rig.fill();
  rig.state->comparePanel()->setMeasureIndex(3);
  REQUIRE(rig.save(path));
  io::SessionFile file = file_at(path);
  // The run is observations in it, and its choices as a run go.
  std::get<io::SessionStations>(file.work.layers.at(0).data).role =
      io::SessionRole::observations;
  file.work.pairing.manual.clear();
  file.work.pairing.against_tide.clear();
  REQUIRE(io::write_session(other, file).has_value());

  rig.open(other);
  CHECK(rig.state->comparePanel()->measureIndex() == 0);
  CHECK(rig.told("Opened other.movs, but not all of it"));
  CHECK_FALSE(rig.sessions->changed());
}

TEST_CASE("a session of another run is shown without its catalogs",
          "[app][sessions]") {
  const mov::test::ScratchDir dir;
  const auto path = dir / "ivan.movs";
  {
    Rig rig;
    rig.fill();
    REQUIRE(rig.save(path));
  }
  Rig later{mov::test::providers::hang};
  later.time.advance(24h * 40);
  later.open(path);
  CHECK(later.sent() == 0);
  CHECK(later.state->details()->has_chart());
  CHECK(later.state->comparePanel()->count() == 3);
  CHECK_FALSE(later.sessions->changed());
}

TEST_CASE("a new session does not offer what was cleared in the last",
          "[app][sessions]") {
  Rig rig;
  rig.state->compare().set().add(pensacola());
  rig.state->comparePanel()->clear();
  REQUIRE(rig.state->comparePanel()->canUndoClear());
  REQUIRE(rig.sessions->start_new());
  CHECK_FALSE(rig.state->comparePanel()->canUndoClear());
}

TEST_CASE("a save before an opened session is all shown loses nothing",
          "[app][sessions]") {
  Rig rig;
  const auto first = rig.files / "ivan.movs";
  const auto second = rig.files / "again.movs";
  rig.fill();
  REQUIRE(rig.save(first));
  REQUIRE(rig.sessions->start_new());
  QObject::connect(rig.sessions, &Sessions::busyChanged, rig.sessions, [&] {
    if (not rig.sessions->opening() and not rig.sessions->saving() and
        not std::filesystem::exists(second)) {
      static_cast<void>(rig.sessions->save_as(second));
    }
  });
  rig.open(first);
  REQUIRE(rig.sessions->file() ==
          app::SessionFileState{app::SavedIn{.path = second}});
  CHECK(file_at(second).answers.size() == file_at(first).answers.size());
}

TEST_CASE("the chart's window and a mark come back", "[app][sessions]") {
  Rig rig;
  const auto path = rig.files / "look.movs";
  rig.fill();
  app::Chart& chart = *rig.state->details()->chart();
  const core::TimeRange span = must(chart.viewport()).span();
  const core::TimeRange window =
      core::TimeRange::make(span.begin() + 1h, span.begin() + 5h).value();
  chart.set_window(window);
  REQUIRE(rig.save(path));
  rig.open(path);
  CHECK(must(chart.viewport()).window() == window);

  const view::LayerId marks = rig.state->projectLayers()->layers()[1].id;
  rig.state->selection()->select(view::HwmRef{.layer = marks, .mark = 3});
  REQUIRE(rig.save(path));
  rig.open(path);
  const auto mark = must(rig.state->selection()->mark());
  CHECK(mark.mark == 3);
  CHECK(mark.layer == rig.state->projectLayers()->layers()[1].id);
  CHECK(mark.layer != marks);
}

TEST_CASE("what holds a layer lets go of it when a session is opened",
          "[app][sessions]") {
  Rig rig;
  const auto path = rig.files / "marks.movs";
  rig.fill();
  REQUIRE(rig.save(path));
  const view::LayerId marks = rig.state->projectLayers()->layers()[1].id;
  rig.state->hwmPlot()->open(app::LayerKey{marks});
  REQUIRE(rig.state->hwmPlot()->active());
  rig.state->shiftForm()->open(
      app::LayerKey{rig.state->projectLayers()->layers()[0].id});
  REQUIRE(rig.state->shiftForm()->active());
  rig.open(path);
  CHECK_FALSE(rig.state->hwmPlot()->active());
  CHECK(rig.state->projectLayers()->find(marks) == nullptr);
  CHECK_FALSE(rig.state->shiftForm()->active());
}

TEST_CASE("a session opened over fetches under way ends them",
          "[app][sessions]") {
  Rig rig;
  const auto path = rig.files / "ivan.movs";
  rig.fill();
  REQUIRE(rig.save(path));

  Rig other{mov::test::providers::hang};
  other.state->selection()->select(pensacola());
  other.time.advance(0ms);
  REQUIRE(mov::test::drive_until([&] { return other.sent() > 0; }, 30s));
  other.open(path);
  CHECK(other.state->details()->has_chart());
  CHECK(mov::test::drive_until(
      [] { return mov::providers::Network::live_jobs() == 0; }, 30s));
}

TEST_CASE("what cannot be read leaves the session as it was",
          "[app][sessions]") {
  Rig rig;
  const auto path = rig.files / "ivan.movs";
  rig.fill();
  REQUIRE(rig.save(path));
  const Seen before = seen(rig);

  SECTION("no such file") {
    rig.open(rig.files / "none.movs");
    CHECK(rig.told("none.movs could not be opened"));
  }
  SECTION("a file that is cut short") {
    const auto cut = rig.files / "cut.movs";
    std::filesystem::copy_file(path, cut);
    std::filesystem::resize_file(cut, std::filesystem::file_size(cut) / 2);
    rig.open(cut);
    CHECK(rig.told("cut.movs could not be opened"));
  }
  SECTION("a throw at any step") {
    const std::string step = GENERATE("read", "convert", "build", "tell");
    Sessions failing{rig.services([step](const char* at) {
      if (step == at) {
        throw std::bad_alloc{};
      }
    })};
    rig.sessions = &failing;
    // It has not saved: the other has.
    rig.open_anyway(path);
    CHECK(rig.told("ivan.movs could not be opened"));
    rig.sessions = &rig.state->sessions();
  }
  SECTION("a cancel") {
    Gate gate;
    Sessions held{rig.services(gate.on_step("tell"))};
    REQUIRE(held.open(path, held.at_stake()));
    REQUIRE(mov::test::drive_until([&] { return gate.reached() == 1; }, 30s));
    held.cancel();
    CHECK_FALSE(held.opening());
    gate.let_go();
    REQUIRE(mov::test::drive_until(
        [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
        30s));
    REQUIRE(rig.settle());
    CHECK_FALSE(rig.told("Opened ivan.movs"));
  }
  CHECK(seen(rig) == before);
  CHECK_FALSE(rig.sessions->changed());
}

TEST_CASE("every kind of work is a change, and no kind of look is",
          "[app][sessions]") {
  Rig rig;
  rig.fill();
  REQUIRE(rig.save(rig.files / "ivan.movs"));
  REQUIRE_FALSE(rig.sessions->changed());
  int told = 0;
  QObject::connect(rig.sessions, &Sessions::changedChanged, rig.sessions,
                   [&] { ++told; });
  app::AppState& state = *rig.state;
  app::ProjectLayerListModel& layers = *state.projectLayers();
  const auto turn = [&rig] { REQUIRE(rig.settle()); };

  SECTION("work") {
    using Edit = std::function<void()>;
    const std::vector<std::pair<const char*, Edit>> edits{
        {"a name",
         [&] {
           layers.rename(app::LayerKey{layers.layers()[0].id},
                         QStringLiteral("x"));
         }},
        {"a layer shown", [&] { layers.setShown(1, true); }},
        {"a layer less", [&] { layers.remove(1); }},
        {"a color", [&] { layers.setPaletteSlot(0, 3); }},
        {"a line", [&] { layers.setLineStyle(0, 2); }},
        {"a role", [&] { layers.setModel(0, false); }},
        {"a plot",
         [&] { layers.set_plot_settings(layers.layers()[1].id, {}); }},
        {"its classes",
         [&] {
           app::HwmClassesForm& form = *state.hwmClassesForm();
           form.open(app::LayerKey{layers.layers()[1].id});
           form.limits()->type(6, QStringLiteral("9"));
           REQUIRE(form.apply());
         }},
        {"a shift",
         [&] {
           const view::LayerId run = layers.layers()[0].id;
           core::SeriesSettings::Fields series =
               app::stations_of(layers.layers()[0])->set().series.fields();
           series.later = 45min;
           REQUIRE(layers.set_series(run, series).has_value());
         }},
        {"how far a pair is",
         [&] {
           state.session_parts().pairs.set_tolerance(
               must(view::PairingTolerance::make(6000)));
         }},
        {"a pair",
         [&] {
           state.session_parts().pairs.pair_by_rule(
               {.layer = layers.layers()[0].id, .station = 0});
         }},
        {"what a run is compared with",
         [&] {
           state.session_parts().pairs.compare_with(layers.layers()[0].id,
                                                    app::Against::measured);
         }},
        {"a type",
         [&] {
           state.stationLayers()->set_shown(
               core::TypeSet{core::StationType::coops_water_level});
         }},
        {"a compared station",
         [&] {
           state.compare().set().remove(
               must(state.compare().set().members()[1]).id);
         }},
        {"a compared line",
         [&] {
           state.compare().set().set_shown(
               must(state.compare().set().members()[1]).id, true);
         }},
        {"a measure", [&] { state.comparePanel()->setMeasureIndex(0); }},
        {"the compared range",
         [&] { state.comparePanel()->range()->chooseRange(2); }}};
    for (const auto& [name, edit] : edits) {
      INFO(name);
      rig.open(rig.files / "ivan.movs");
      REQUIRE_FALSE(rig.sessions->changed());
      told = 0;
      edit();
      CHECK(rig.sessions->changed());
      // The classes are told of once the pool has sorted the marks into them.
      CHECK(mov::test::drive_until([&] { return told > 0; }, 30s));
      turn();
      CHECK(told == 1);
      // Nothing to lose, so that the next one opens.
      REQUIRE(rig.sessions->start_new());
    }
  }
  SECTION("look") {
    state.mapCamera()->setPosition({.lat = 10, .lon = 10}, 3);
    state.comparePanel()->setComparing(false);
    state.compare().set().highlight(std::nullopt);
    state.details()->chart()->zoomAt(0.5, 0.5);
    turn();
    state.selection()->select(buoy());
    turn();
    state.query()->chooseRange(2);
    turn();
    CHECK_FALSE(rig.sessions->changed());
    CHECK(told == 0);
  }
  SECTION("a catalog that comes") {
    state.stationLayers()->install<Coops>(layer_of<Coops>(coops_stations()));
    state.stationLayers()->install<Ndbc>(layer_of<Ndbc>(two_ndbc_stations()));
    turn();
    CHECK_FALSE(rig.sessions->changed());
  }
}

TEST_CASE("a site's series that come after a save are no change",
          "[app][sessions]") {
  Rig rig;
  rig.state->compare().set().add(ref<Usgs>("USGS-01646500"));
  // Taken now, before the site has said what it measures.
  REQUIRE(rig.sessions->save_as(rig.files / "river.movs") ==
          Sessions::SaveStart::started);
  const auto choice = [&rig] {
    return must(rig.state->compare().set().members()[0]).choice;
  };
  const view::MemberChoice before = choice();
  REQUIRE(rig.settle());
  REQUIRE_FALSE(choice() == before);
  CHECK_FALSE(rig.sessions->changed());
}

TEST_CASE("without a file a session is changed once it is worth keeping",
          "[app][sessions]") {
  Rig rig;
  rig.state->selection()->select(pensacola());
  REQUIRE(rig.settle());
  CHECK_FALSE(rig.sessions->changed());
  rig.state->compare().set().add(pensacola());
  CHECK(rig.sessions->changed());
  rig.state->comparePanel()->clear();
  CHECK_FALSE(rig.sessions->changed());
  add_table(*rig.state->projectLayers(), run_table(), QStringLiteral("a.nc"));
  CHECK(rig.sessions->changed());
}

TEST_CASE("an open loses no more than the user agreed to", "[app][sessions]") {
  Rig rig;
  const auto path = rig.files / "ivan.movs";
  CHECK_FALSE(rig.sessions->at_stake().has_value());
  rig.fill();
  REQUIRE(rig.save(path));
  CHECK_FALSE(rig.sessions->at_stake().has_value());
  app::ProjectLayerListModel& layers = *rig.state->projectLayers();
  layers.setShown(1, true);
  std::vector<std::filesystem::path> held;
  QObject::connect(
      rig.sessions, &Sessions::openHeld, rig.sessions,
      [&](const std::filesystem::path& file) { held.push_back(file); });
  const auto agreed = rig.sessions->at_stake();
  REQUIRE(agreed.has_value());

  SECTION("nothing") {
    rig.open(path);
    CHECK(held == std::vector{path});
    CHECK(layers.layers()[1].shown);
  }
  SECTION("these changes") {
    REQUIRE(rig.sessions->open(path, agreed));
    REQUIRE(rig.settle());
    CHECK(held.empty());
    CHECK_FALSE(layers.layers()[1].shown);
  }
  SECTION("but not later ones") {
    layers.setModel(0, false);
    REQUIRE(rig.sessions->open(path, agreed));
    REQUIRE(rig.settle());
    CHECK(held == std::vector{path});
    CHECK(layers.layers()[1].shown);
  }
  SECTION("or what is saved since") {
    layers.setModel(0, false);
    REQUIRE(rig.save(path));
    REQUIRE(rig.sessions->open(path, agreed));
    REQUIRE(rig.settle());
    CHECK(held.empty());
  }
}

TEST_CASE("a change made while a file is read holds it back",
          "[app][sessions]") {
  Rig rig;
  const auto path = rig.files / "ivan.movs";
  rig.fill();
  REQUIRE(rig.save(path));
  REQUIRE(rig.sessions->start_new());
  Gate gate;
  Sessions slow{rig.services(gate.on_step())};
  int held = 0;
  QObject::connect(&slow, &Sessions::openHeld, &slow, [&held] { ++held; });
  REQUIRE(slow.open(path));
  CHECK(slow.opening());
  rig.time.advance(Sessions::progress_delay);
  CHECK(rig.told("Opening ivan.movs… [Cancel]"));
  add_table(*rig.state->projectLayers(), run_table(), QStringLiteral("a.nc"));
  gate.let_go();
  rig.sessions = &slow;
  REQUIRE(rig.settle());
  CHECK(rig.state->projectLayers()->count() == 1);
  CHECK(held == 1);
  // Nothing was opened, and nothing is under way.
  CHECK(rig.toasts().empty());
}

TEST_CASE("a file that another program wrote is not replaced by a save",
          "[app][sessions]") {
  Rig rig;
  const auto path = rig.files / "ivan.movs";
  CHECK(rig.sessions->save() == Sessions::SaveStart::needs_path);
  rig.fill();
  REQUIRE(rig.save(path));
  rig.state->projectLayers()->setShown(1, true);
  {
    std::ofstream{path} << "not ours";
  }
  const auto text = [&path] {
    std::string line;
    std::ifstream in{path};
    std::getline(in, line);
    return line;
  };
  std::vector<Sessions::End> ends;
  QObject::connect(rig.sessions, &Sessions::saveEnded, rig.sessions,
                   [&](Sessions::End end) { ends.push_back(end); });
  REQUIRE(rig.sessions->save() == Sessions::SaveStart::started);
  REQUIRE(rig.settle());
  CHECK(text() == "not ours");
  CHECK(rig.sessions->changed());
  REQUIRE(rig.save(path));
  CHECK(file_at(path).work.layers.at(1).shown);
  CHECK_FALSE(rig.sessions->changed());
  CHECK(ends ==
        std::vector{Sessions::End::changed_on_disk, Sessions::End::done});
}

TEST_CASE("one is saved or opened at a time", "[app][sessions]") {
  Rig rig;
  const auto path = rig.files / "ivan.movs";
  rig.fill();
  REQUIRE(rig.save(path));
  Gate gate;
  Sessions held{rig.services(gate.on_step())};
  rig.sessions = &held;
  SECTION("none is opened or started while one is saved") {
    const auto other = rig.files / "other.movs";
    REQUIRE(held.save_as(other) == Sessions::SaveStart::started);
    REQUIRE(held.saving());
    CHECK_FALSE(held.open(path));
    CHECK_FALSE(held.opening());
    CHECK_FALSE(held.start_new());
    CHECK(held.save_as(path) == Sessions::SaveStart::refused);
    CHECK(rig.told("A session is being saved"));
    gate.let_go();
    REQUIRE(rig.settle());
    CHECK(held.file() == app::SessionFileState{app::SavedIn{.path = other}});
  }
  SECTION("none is saved while one is opened") {
    REQUIRE(held.start_new());
    REQUIRE(held.open(path));
    REQUIRE(held.opening());
    CHECK(held.save_as(path) == Sessions::SaveStart::refused);
    CHECK(rig.told("A session is being opened"));
    gate.let_go();
    REQUIRE(rig.settle());
    CHECK(held.file() == app::SessionFileState{app::SavedIn{.path = path}});
  }
  CHECK(rig.state->projectLayers()->count() == 2);
}

TEST_CASE("a save can start while the end of a cancelled one is told",
          "[app][sessions]") {
  Rig rig;
  add_table(*rig.state->projectLayers(), run_table(), QStringLiteral("a.nc"));
  const auto first = rig.files / "the first of two files.movs";
  const auto second = rig.files / "the second of two files.movs";
  std::vector<std::filesystem::path> used;
  QObject::connect(
      rig.sessions, &Sessions::fileUsed, rig.sessions,
      [&used](const std::filesystem::path& path) { used.push_back(path); });
  std::vector<Sessions::SaveStart> starts;
  QObject::connect(rig.sessions, &Sessions::fileChanged, rig.sessions, [&] {
    if (starts.empty()) {
      starts.push_back(rig.sessions->save_as(second));
    }
  });
  // Held until save_as is back: a save that is over by then is told inside it.
  mov::test::GlobalPool pool{1};
  pool.hold(1);
  REQUIRE(rig.sessions->save_as(first) == Sessions::SaveStart::started);
  pool.release();
  // It is written, and nobody has heard of that yet: too late to cancel it.
  const auto patience = std::chrono::steady_clock::now() + 30s;
  while (QThreadPool::globalInstance()->activeThreadCount() != 0 and
         std::chrono::steady_clock::now() < patience) {
    std::this_thread::yield();
  }
  REQUIRE(std::filesystem::exists(first));
  rig.sessions->cancel();
  REQUIRE(mov::test::drive_until([&used] { return used.size() == 2; }, 30s));
  CHECK(starts == std::vector{Sessions::SaveStart::started});
  CHECK(used == std::vector{first, second});
  REQUIRE(rig.settle());
  CHECK(rig.sessions->file() ==
        app::SessionFileState{app::SavedIn{.path = second}});
}

TEST_CASE("an error leaves the file, and the changes unsaved",
          "[app][sessions]") {
  Rig rig;
  rig.fill();
  REQUIRE(rig.sessions->save_as(rig.files / "no/such/folder.movs") ==
          Sessions::SaveStart::started);
  REQUIRE(rig.settle());
  CHECK(rig.told("folder.movs was not saved"));
  CHECK(rig.sessions->changed());
  CHECK_FALSE(rig.sessions->has_file());
}

TEST_CASE("the user's camera and types are theirs while a session has a file",
          "[app][sessions]") {
  Rig rig;
  const auto path = rig.files / "ivan.movs";
  rig.fill();
  REQUIRE(rig.save(path));
  REQUIRE(rig.sessions->start_new());
  const core::TypeSet mine{core::StationType::coops_water_level};
  rig.state->stationLayers()->set_shown(mine);
  // The session has another one selected, which is the last but one here.
  rig.state->selection()->select(buoy());
  REQUIRE(rig.settle());
  rig.state->mapCamera()->setPosition({.lat = 41, .lon = -70}, 6);
  rig.time.advance(app::MapCamera::settle_delay);
  const auto remembered = [&rig] { return rig.settings.current().remembered; };
  const auto before = remembered();

  rig.open(path);
  CHECK(rig.state->stationLayers()->shown() ==
        core::TypeSet{core::StationType::ndbc_buoy});
  CHECK(rig.state->mapCamera()->position().center().lat() == 30.25);
  rig.state->mapCamera()->setPosition({.lat = 5, .lon = 5}, 4);
  rig.time.advance(app::MapCamera::settle_delay);
  rig.state->stationLayers()->set_shown({});
  CHECK(remembered().camera == before.camera);
  CHECK(remembered().network_types == before.network_types);
  // Nor is what the session shows a station that the user looked for.
  CHECK(remembered().recents == before.recents);

  std::vector<double> flown;
  QObject::connect(rig.state->mapCamera(), &app::MapCamera::moveRequested,
                   rig.sessions,
                   [&](app::GeoPoint to, double) { flown.push_back(to.lat); });
  REQUIRE(rig.sessions->start_new());
  CHECK(rig.state->stationLayers()->shown() == mine);
  CHECK(flown == std::vector{41.0});
}

TEST_CASE("a file that has more than is shown is not written over",
          "[app][sessions]") {
  Rig rig;
  const auto path = rig.files / "newer.movs";
  const std::string text = mov::test::read_bytes(
      mov::test::fixture("io/session/full_before_tide.jsonl"));
  const std::string_view known = R"("of":"model_minus_observed")";
  std::string newer = text;
  if (const auto at = newer.find(known); at != std::string::npos) {
    newer.replace(at, known.size(), R"("of":"spectrum")");
  }
  const std::string_view version = R"("version":"1.0")";
  const auto at_version = newer.find(version);
  REQUIRE(at_version != std::string::npos);
  newer.replace(at_version, version.size(), R"("version":"1.1")");
  REQUIRE(newer.contains("spectrum"));
  std::ofstream{path, std::ios::binary} << newer;
  rig.open(path);
  const auto* const part =
      std::get_if<app::OpenedInPart>(&rig.sessions->file());
  REQUIRE(part != nullptr);
  CHECK(part->path == path);
  CHECK(rig.told("Opened newer.movs, but not all of it"));
  CHECK(rig.sessions->save() == Sessions::SaveStart::needs_path);
  REQUIRE(rig.save(rig.files / "mine.movs"));
  CHECK(std::holds_alternative<app::SavedIn>(rig.sessions->file()));
}

TEST_CASE("no text of a file reaches the user raw", "[app][sessions]") {
  Rig rig;
  const auto path = rig.files / "evil.movs";
  add_table(*rig.state->projectLayers(), run_table(), QStringLiteral("a.nc"));
  // A line end, and a mark that turns the text after it around.
  rig.state->projectLayers()->rename(
      app::LayerKey{rig.state->projectLayers()->layers()[0].id},
      QStringLiteral("one\ntwo \u202Egnp.exe \\server\\x"));
  REQUIRE(rig.save(path));
  const auto name = [&rig] {
    return rig.state->projectLayers()->layers()[0].name;
  };
  rig.open(path);
  const QString plain = name();
  CHECK(plain == QStringLiteral("one two \\u{202E}gnp.exe \\server\\x"));
  // And again it is the same.
  REQUIRE(rig.save(path));
  rig.open(path);
  CHECK(name() == plain);
}

TEST_CASE("a layer that no session can hold is told of when it is added",
          "[app][sessions]") {
  Rig rig;
  add_table(*rig.state->projectLayers(), table_no_file_holds(),
            QStringLiteral("odd.nc"));
  REQUIRE(mov::test::drive_until(
      [&] { return rig.told("odd.nc cannot be saved in a session"); }, 30s));
  REQUIRE(rig.save(rig.files / "odd.movs"));
  CHECK_FALSE(rig.sessions->has_file());
}

TEST_CASE("layers that are too large for a file are told of once",
          "[app][sessions]") {
  Rig rig;
  app::SessionsServices services = rig.services();
  services.largest = io::session_load(*run_table()) + 1;
  const Sessions small{services};
  const auto add = [&rig] {
    add_table(*rig.state->projectLayers(), run_table(), QStringLiteral("a.nc"));
    REQUIRE(mov::test::drive_until(
        [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
        30s));
    REQUIRE(rig.settle());
  };
  add();
  CHECK_FALSE(rig.told("This session is too large to be saved"));
  add();
  CHECK(rig.told("This session is too large to be saved"));
  add();
  CHECK(rig.toasts().size() == 1);
}
