// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The application's view-models with a session in them, for the tests of what
// saves, opens and starts one.

#include <QtCore/qnamespace.h>

#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "catalog_test_support.hpp"
#include "hwm_fixtures.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/compare.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/session_parts.hpp"
#include "mov/app/sessions.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing_tolerance.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace mov::test::app {

[[nodiscard]] inline view::StationRef pensacola() {
  return ref<Coops>("8729840");
}
[[nodiscard]] inline view::StationRef buoy() { return ref<Ndbc>("41002"); }

/// Runs the loop until nothing is on the pool.
[[nodiscard]] inline bool pool_is_idle() {
  return mov::test::drive_until(
      [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
      std::chrono::seconds{30});
}

struct SessionRig : AppStateRig {
  explicit SessionRig(
      providers::FakeTransport::Script script = mov::test::providers::answer)
      : AppStateRig{std::move(script), mov::app::no_usgs_key, test_now()} {
    state->stationLayers()->install<Coops>(layer_of<Coops>(coops_stations()));
    state->stationLayers()->install<Ndbc>(layer_of<Ndbc>(two_ndbc_stations()));
  }

  [[nodiscard]] std::size_t sent() const { return fake.log->requests.size(); }

  /// What was posted until now has been done.
  [[nodiscard]] bool turn() const {
    bool done = false;
    QMetaObject::invokeMethod(
        sessions, [&done] { done = true; }, Qt::QueuedConnection);
    return mov::test::drive_until([&done] { return done; },
                                  std::chrono::seconds{30});
  }
  /// Runs the loop until no data are on their way and no session is.
  [[nodiscard]] bool settle() {
    return turn() and
           mov::test::drive_until(
               [this] {
                 time.advance(std::chrono::milliseconds{0});
                 return not sessions->opening() and not sessions->saving() and
                        state->details()->kind() !=
                            mov::app::Details::Kind::Loading and
                        not state->details()->refreshing() and
                        std::ranges::none_of(
                            state->compare().set().members(),
                            [&](const auto& m) {
                              return m and state->compare().data().takes_cancel(
                                               m->id);
                            });
               },
               std::chrono::seconds{30});
  }
  [[nodiscard]] bool save(const std::filesystem::path& path) {
    return sessions->save_as(path) == mov::app::Sessions::SaveStart::started and
           settle();
  }
  void open(const std::filesystem::path& path) {
    sessions->open(path);
    REQUIRE(settle());
  }

  /// What another Sessions over the same view-models works with.
  [[nodiscard]] mov::app::SessionsServices services(
      std::function<void(const char*)> on_step = {}) {
    return {.parts = state->session_parts(),
            .toasts = *state->notifications(),
            .settings = settings,
            .display = *state->displaySetting(),
            .clock = time,
            .timers = time,
            .on_step = std::move(on_step)};
  }

  /// "title [action]" of every toast shown.
  [[nodiscard]] std::vector<std::string> toasts() const {
    const mov::app::NotificationListModel& model = *state->notifications();
    std::vector<std::string> out;
    for (int row = 0; row < model.rowCount({}); ++row) {
      const auto cell = [&](int role) {
        return model.data(model.index(row), role);
      };
      std::string line = cell(mov::app::NotificationListModel::TitleRole)
                             .toString()
                             .toStdString();
      for (const QString& action :
           cell(mov::app::NotificationListModel::ActionsRole).toStringList()) {
        line += " [" + action.toStdString() + "]";
      }
      out.push_back(line);
    }
    return out;
  }
  [[nodiscard]] bool told(const std::string& line) const {
    return std::ranges::contains(toasts(), line);
  }
  /// Presses the first action of the toast that starts with `title`.
  void press(std::string_view title) {
    const std::vector<std::string> lines = toasts();
    const auto at = std::ranges::find_if(lines, [&](const std::string& line) {
      return line.starts_with(title);
    });
    REQUIRE(at != lines.end());
    state->notifications()->act(static_cast<int>(at - lines.begin()), 0);
  }

  /// Every kind of work, and somewhere to look. No setting of it is the one
  /// that a new layer or session has, so that one that is lost on the way is
  /// missed.
  void fill() {
    mov::app::CompareSet& set = state->compare().set();
    // Before the run is there, so that it is compared in its own datum, and
    // selected in the run's: two questions.
    set.add(pensacola());
    mov::app::ProjectLayerListModel& layers = *state->projectLayers();
    const view::LayerId run =
        add_table(layers, run_table(), QStringLiteral("run.nc"));
    layers.setModel(0, true);
    layers.setOwnColor(0, QStringLiteral("#0080ff"));
    layers.setLineStyle(0, 1);
    layers.rename(mov::app::LayerKey{run}, QStringLiteral("Ivan, run 3"));
    core::SeriesSettings::Fields series =
        mov::app::stations_of(layers.layers()[0])->set().series.fields();
    series.later = std::chrono::minutes{30};
    REQUIRE(layers.set_series(run, series).has_value());
    const view::LayerId marks =
        add_marks(layers, QStringLiteral("ivan_marks.csv"), spread_marks());
    layers.set_plot_settings(
        marks, {.intercept = core::Intercept::free, .band = std::nullopt});
    layers.set_classes(marks, core::ErrorClasses::feet_default());
    layers.setShown(1, false);
    mov::app::RunPairs& pairs = state->session_parts().pairs;
    pairs.set_tolerance(must(view::PairingTolerance::make(5000)));
    pairs.pair_with({.layer = run, .station = 0}, pensacola());
    pairs.compare_with(run, mov::app::Against::predicted_tide);
    state->stationLayers()->set_shown(
        core::TypeSet{core::StationType::ndbc_buoy});
    set.add(buoy());
    set.add(view::ProjectStationRef{.layer = run, .station = 1});
    state->selection()->select(pensacola());
    state->mapCamera()->setPosition({.lat = 30.25, .lon = -87.5}, 9.0);
    REQUIRE(settle());
    set.set_shown(must(set.members()[1]).id, false);
    set.highlight(must(set.members()[0]).id);
    state->comparePanel()->setMeasureIndex(2);
    state->comparePanel()->setComparing(true);
    time.advance(mov::app::MapCamera::settle_delay);
  }

  mov::test::ScratchDir files;
  mov::app::Sessions* sessions = &state->sessions();
};

/// Holds what a Sessions does on the pool until it is let go, or this ends.
/// It yields, as GlobalPool does: no test may wait on another thread.
class Gate {
 public:
  Gate() = default;
  Gate(const Gate&) = delete;
  Gate& operator=(const Gate&) = delete;
  Gate(Gate&&) = delete;
  Gate& operator=(Gate&&) = delete;
  ~Gate() { let_go(); }

  void let_go() { state_->open.store(true); }
  /// Waits at the step called `at`, or at each when that is empty.
  [[nodiscard]] std::function<void(const char*)> on_step(
      std::string at = {}) const {
    return [state = state_, at = std::move(at)](const char* step) {
      if (at.empty() or at == step) {
        ++state->reached;
        while (not state->open.load()) {
          std::this_thread::yield();
        }
      }
    };
  }
  /// How many steps have come to it.
  [[nodiscard]] int reached() const { return state_->reached.load(); }

 private:
  struct State {
    std::atomic<bool> open = false;
    std::atomic<int> reached = 0;
  };
  std::shared_ptr<State> state_ = std::make_shared<State>();
};

}  // namespace mov::test::app
