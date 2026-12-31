// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A run beside CO-OPS's gauge at Pensacola, for the tests of what is compared
// with it.

#include <QLatin1String>
#include <QString>
#include <QUrlQuery>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "catalog_test_support.hpp"
#include "details_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/details.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace mov::test::app {

using mov::test::providers::answer;

/// Adds `table` to `projects` as the model run `name`; its id.
inline view::LayerId add_run(mov::app::ProjectLayerListModel& projects,
                             std::shared_ptr<const core::StationTable> table,
                             QString name) {
  const view::LayerId id =
      add_table(projects, std::move(table), std::move(name));
  projects.setModel(projects.rowCount({}) - 1, true);
  return id;
}

/// The other networks' catalogs could not be read: no gauge of theirs is to
/// come.
inline void without_other_networks(mov::app::StationLayers& layers) {
  layers.set_unavailable<Usgs>();
  layers.set_unavailable<Ndbc>();
}

/// Pensacola's gauge, as what is asked of one names it.
[[nodiscard]] inline view::GaugeRef pensacola_gauge() {
  return view::CatalogRef<Coops>{
      .id = mov::test::providers::station<Coops>("8729840")};
}

/// The first station of `run`.
[[nodiscard]] inline view::StationRef station_of_run(view::LayerId run) {
  return view::ProjectStationRef{.layer = run, .station = 0};
}

/// The time of run_of_five_days.
[[nodiscard]] inline core::TimeRange five_days() {
  using namespace std::chrono_literals;
  const core::Time start = mov::test::providers::at(
      std::chrono::year{2020} / std::chrono::September / 14);
  return mov::test::providers::span(start, start + 120h);
}

/// Whether `r` asks CO-OPS for `product`.
[[nodiscard]] inline bool asks_for(const HttpRequest& r, const char* product) {
  return mov::test::providers::is_coops(r) and
         QUrlQuery{r.url}.queryItemValue(QStringLiteral("product")) ==
             QLatin1String{product};
}

/// CO-OPS has nothing at that time.
[[nodiscard]] inline FakeResponse no_data() {
  return mov::test::providers::json(
      mov::test::providers::bytes_of("io/coops/error_no_data.json"));
}
/// CO-OPS refuses.
[[nodiscard]] inline FakeResponse refusal() {
  return mov::test::providers::json(
      mov::test::providers::bytes_of(
          "io/coops/error_datum_not_at_station.json"),
      400);
}

/// How many requests `fake` got whose URL contains `part`.
[[nodiscard]] inline std::ptrdiff_t sent_with(
    const mov::test::providers::FakeNetwork& fake, const QString& part) {
  const std::vector<QString> urls = fake.log->urls();
  return std::ranges::count_if(
      urls, [&part](const QString& url) { return url.contains(part); });
}

/// Details with one run at Pensacola's gauge, "Fine mesh", and no gauge of
/// another network to come.
struct RunRig : DetailsRig {
  explicit RunRig(mov::test::providers::FakeTransport::Script script = answer,
                  bool coops_catalog = true)
      : DetailsRig{std::move(script), coops_catalog} {
    without_other_networks(layers);
  }

  /// Selects the run's station and waits for its line and its gauge's three:
  /// observed, predicted, residual.
  void select_run() {
    select(station_of_run(run));
    REQUIRE(shows(4));
  }
  /// Runs the loop until `lines` lines are on the chart and nothing is asked.
  [[nodiscard]] bool shows(std::size_t lines) {
    return mov::test::drive_until(
        [this, lines] {
          time.advance(0ms);  // a gauge is asked in the next turn
          return details.kind() == mov::app::Details::Kind::Ready and
                 not details.refreshing() and series().size() == lines;
        },
        30s);
  }
  [[nodiscard]] std::span<const mov::app::ChartSeries> series() {
    return details.chart()->content().series();
  }
  /// Runs the loop until `note` is why no gauge is there.
  [[nodiscard]] bool notes(const QString& note) {
    return mov::test::drive_until(
        [this, &note] {
          time.advance(0ms);
          return this->note() == note;
        },
        30s);
  }

  view::LayerId run =
      add_run(projects, run_of_five_days(), QStringLiteral("Fine mesh"));
};

}  // namespace mov::test::app
