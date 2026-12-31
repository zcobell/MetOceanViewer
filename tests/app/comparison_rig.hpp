// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// "Model comparison" over a run at Pensacola's gauge, for its own tests
// (test_comparison_card.cpp) and for those of the block that shows it
// (tests/ui/test_model_comparison.cpp).

#include <QLatin1Char>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/comparison_card.hpp"
#include "mov/app/comparison_models.hpp"
#include "mov/app/pair_picker.hpp"
#include "mov/app/query.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/units.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/layer_id.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace mov::test::app {

using mov::app::ComparisonCard;
using mov::app::MeasureRow;
using mov::app::PairPicker;
using mov::app::RunRow;

/// CO-OPS with a value for every hour that is asked for: `answer` has three at
/// its start.
[[nodiscard]] inline FakeResponse answer_every_hour(const HttpRequest& r) {
  return mov::test::providers::is_coops(r)
             ? mov::test::providers::coops_answer_until(r, test_now())
             : answer(r);
}

/// CO-OPS that observed storm_level in every hour of five_days, whatever is
/// asked, and predicts as answer_every_hour.
[[nodiscard]] inline FakeResponse storm_of_five_days(const HttpRequest& r) {
  if (not asks_for(r, "water_level")) {
    return answer_every_hour(r);
  }
  QStringList rows;
  std::ranges::transform(
      std::views::iota(0, 121), std::back_inserter(rows), [](int hour) {
        return QStringLiteral(
                   R"({"t":"2020-09-%1 %2:00","v":"%3","s":"0","f":"0,0,0,0","q":"v"})")
            .arg(14 + (hour / 24))
            .arg(hour % 24, 2, 10, QLatin1Char('0'))
            .arg(storm_level(hour), 0, 'f', 3);
      });
  return mov::test::providers::json(
      QStringLiteral(R"({"metadata":{"id":"8729840"},"data":[%1]})")
          .arg(rows.join(QLatin1Char(',')))
          .toUtf8());
}

/// Hourly winds of five_days from CO-OPS, whatever is asked.
[[nodiscard]] inline FakeResponse winds_of_five_days(const HttpRequest& r) {
  if (not asks_for(r, "wind")) {
    return answer(r);
  }
  QStringList rows;
  std::ranges::transform(
      std::views::iota(0, 121), std::back_inserter(rows), [](int hour) {
        return QStringLiteral(
                   R"({"t":"2020-09-%1 %2:00","s":"%3","d":"180.0","dr":"S","g":"5.0","f":"0,0"})")
            .arg(14 + (hour / 24))
            .arg(hour % 24, 2, 10, QLatin1Char('0'))
            .arg(1.0 + (0.1 * (hour % 5)));
      });
  return mov::test::providers::json(
      QStringLiteral(R"({"metadata":{"id":"8729840"},"data":[%1]})")
          .arg(rows.join(QLatin1Char(',')))
          .toUtf8());
}

/// Pensacola's gauge with a wind vane.
[[nodiscard]] inline std::shared_ptr<const io::CoopsCatalog>
pensacola_with_wind() {
  return catalog_of<Coops>(mov::test::catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute", "hourly"], "met": ["wind"],
           "predictions": "any_interval",
           "datums_offered": ["MHHW", "MSL", "MLLW", "NAVD88"],
           "datums": {"MHHW": 0.195, "MLLW": -0.188, "NAVD88": -0.09}}})"));
}

struct CardRig : RunRig {
  explicit CardRig(mov::test::providers::FakeTransport::Script script = answer)
      : RunRig{std::move(script)} {}

  /// Runs the loop until `is` holds.
  [[nodiscard]] bool until(const std::function<bool()>& is) {
    return mov::test::drive_until(
        [this, &is] {
          time.advance(0ms);
          return is();
        },
        30s);
  }
  /// Runs the loop until the table has `runs` rows, each with its numbers or
  /// its reason.
  [[nodiscard]] bool has_rows(std::size_t runs) {
    return until([this, runs] {
      return card.hasRuns() and rows().size() == runs and card.is_settled() and
             std::ranges::none_of(rows(), &RunRow::waiting);
    });
  }
  /// Shows Pensacola over the runs' five days.
  void select_gauge() {
    select(pensacola());
    const auto range = five_days();
    REQUIRE(query.setCustomRange(range.begin().time_since_epoch().count(),
                                 range.end().time_since_epoch().count()) ==
            mov::app::Query::RangeOutcome::Accepted);
    time.advance(0ms);
  }
  [[nodiscard]] const std::vector<RunRow>& rows() {
    return card.runs()->rows();
  }
  [[nodiscard]] QString measure(const QString& name, qsizetype column) {
    const std::vector<MeasureRow>& all = card.measures()->rows();
    const auto row = std::ranges::find(all, name, &MeasureRow::name);
    REQUIRE(row != all.end());
    return row->values.at(column);
  }
  /// What the tiles shown say.
  [[nodiscard]] QStringList tiles() {
    const mov::app::StatListModel& model = *card.tiles();
    QStringList all;
    for (int row = 0; row < model.rowCount({}); ++row) {
      all << model.data(model.index(row), mov::app::StatListModel::LineRole)
                 .toString();
    }
    return all;
  }
  /// A label of the pair's list.
  [[nodiscard]] QStringList choices(int role = PairPicker::LabelRole) {
    const PairPicker& picker = *card.pairs();
    QStringList all;
    for (int row = 0; row < picker.rowCount({}); ++row) {
      all << picker.data(picker.index(row), role).toString();
    }
    return all;
  }

  ComparisonCard card{{.details = details,
                       .comparison = comparison,
                       .pairs = pairs,
                       .query = query,
                       .display = display,
                       .stations = {.catalogs = layers,
                                    .projects = projects,
                                    .answers = &saved}},
                      time,
                      time};
};

/// A water level over the five days, above `datum`; hourly.
[[nodiscard]] inline view::LayerId add_level(
    CardRig& rig, std::optional<core::VerticalDatum> datum,
    const QString& name) {
  auto meta = core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                                      .unit = core::LengthUnit::meter});
  return add_run(rig.projects,
                 run_of({datum ? must(std::move(meta).assume_datum(*datum))
                               : std::move(meta)},
                        {}, five_days()),
                 name);
}

}  // namespace mov::test::app
