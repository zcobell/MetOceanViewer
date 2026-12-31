// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Details over a fetch that a FakeTransport answers: shared by the tests of
// its state and rows (test_details.cpp) and of its chart
// (test_details_chart.cpp).

#pragma once

#include <QModelIndex>
#include <QString>
#include <QStringList>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "catalog_test_support.hpp"
#include "mov/app/comparison_reason.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/time.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/display.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::test::app {

using mov::test::providers::FakeTransport;
using namespace std::chrono_literals;

inline const auto pensacola = [] { return ref<Coops>("8729840"); };
inline const auto buoy = [] { return ref<Ndbc>("41002"); };
inline const auto river = [] { return ref<Usgs>("USGS-01646500"); };

/// Details over a SelectionFetch, a FakeTransport and a ManualTime that starts
/// at `now`, with Pensacola's catalog installed unless `coops_catalog` is
/// false.
struct DetailsRig {
  explicit DetailsRig(FakeTransport::Script script, bool coops_catalog = true,
                      core::Time now = test_now(),
                      fetch::RetryPolicy retry = fetch::RetryPolicy::defaults())
      : time{now},
        fake{providers::fake_network(std::move(script),
                                     mov::providers::NetworkOptions{
                                         .retry = retry, .clock_start = now})} {
    if (coops_catalog) {
      layers.install<Coops>(layer_of<Coops>(coops_stations()));
    }
  }

  /// Selects `station` and runs the zero-delay restart.
  void select(const view::StationRef& station) {
    selection.select(station);
    time.advance(0ms);
  }
  /// Runs the loop until Details waits for no data.
  [[nodiscard]] bool settle() {
    return mov::test::drive_until(
        [this] {
          time.advance(0ms);  // what is asked in the next turn
          return details.kind() != mov::app::Details::Kind::Loading and
                 not details.refreshing();
        },
        30s);
  }
  [[nodiscard]] std::size_t sent() const { return fake.log->requests.size(); }

  [[nodiscard]] QString series_role(int row, int role) {
    const mov::app::SeriesListModel& model = *details.series();
    return model.data(model.index(row), role).toString();
  }
  [[nodiscard]] QStringList stat_values() {
    const mov::app::StatListModel& model = *details.stats();
    QStringList values;
    for (int row = 0; row < model.rowCount({}); ++row) {
      values.push_back(
          model.data(model.index(row), mov::app::StatListModel::ValueRole)
              .toString());
    }
    return values;
  }

  /// Why no gauge's line is beside the run's station that is shown; empty
  /// where one is, and where none is to be.
  [[nodiscard]] QString note() const {
    const auto* const shown = std::get_if<mov::app::Ready>(&details.state());
    const auto subject = shown != nullptr ? mov::app::comparison_subject(
                                                shown->arrival, *shown->shown)
                                          : std::nullopt;
    const auto* const at =
        subject and comparison.pairing()
            ? std::get_if<view::ProjectStationRef>(&subject->station)
            : nullptr;
    return at != nullptr
               ? mov::app::reason_without_gauge(
                     comparison.gauge(), *at, subject->quantity, pairs.inputs(),
                     {.catalogs = layers, .projects = projects})
                     .text
               : QString{};
  }

  mov::test::ManualTime time;
  mov::test::FakeZones zones{{"UTC", "America/Chicago"}};
  mov::test::providers::FakeNetwork fake;
  mov::test::providers::DataProviderSet providers{*fake.network};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  mov::app::ProjectLayerListModel projects;
  mov::app::SettingsStore settings{view::UserSettings{}};
  mov::app::DisplaySetting display{settings, zones, time};
  mov::app::SavedAnswers saved;
  mov::app::RunPairs pairs{projects, layers};
  mov::app::Query query{selection,
                        {.layers = layers, .pairs = pairs, .saved = saved},
                        time,
                        display};

  /// The display inputs now.
  [[nodiscard]] mov::app::DisplayInputs inputs() const {
    return mov::app::display_inputs(display.choice(), query.request().station);
  }

  /// Sets the display zone setting to `id`.
  void set_zone(std::string_view id) {
    settings.update([zone = *view::ZoneId::make(id)](view::UserSettings& s) {
      s.preferences.display.zone = zone;
    });
  }
  mov::app::SelectionFetch fetch{
      {.selection = selection, .query = query, .saved = saved},
      providers.refs(),
      time,
      time};
  mov::app::ModelComparison comparison{
      {.pairs = pairs, .layers = projects, .query = query, .saved = saved},
      providers.refs(),
      time,
      time};
  mov::app::Details details{
      {.selection = selection,
       .query = query,
       .display = display,
       .comparison = comparison},
      fetch,
      {.catalogs = layers, .projects = projects, .answers = &saved},
      time,
      time,
      time};
};

}  // namespace mov::test::app
