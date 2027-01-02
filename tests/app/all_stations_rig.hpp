// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A run with many stations at CO-OPS's gauges, and "Compare all stations" over
// it, for its own tests (test_all_stations.cpp) and those of its dialog
// (tests/ui/test_all_stations_dialog.cpp).

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "catalog_test_support.hpp"
#include "comparison_rig.hpp"
#include "export_test_support.hpp"
#include "mov/app/all_stations.hpp"
#include "mov/app/all_stations_job.hpp"
#include "mov/app/all_stations_table.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace mov::test::app {

/// Gauge `i`, and the station of a run beside it.
[[nodiscard]] inline double gauge_lat(std::size_t i) {
  return 29.0 + (0.01 * static_cast<double>(i));
}
inline constexpr double gauge_lon = -88.0;
[[nodiscard]] inline std::string gauge_id(std::size_t i) {
  return std::to_string(8'600'000 + i);
}

/// `count` gauges of CO-OPS, "Gauge 0" and on. Those of `without_navd88` are
/// on MLLW and its like only.
[[nodiscard]] inline std::shared_ptr<const io::CoopsCatalog> many_gauges(
    std::size_t count, std::optional<std::size_t> without_navd88 = {}) {
  std::string stations;
  std::ranges::for_each(
      std::views::iota(std::size_t{0}, count), [&](std::size_t i) {
        stations += std::format(
            R"({}{{"id":"{}","name":"Gauge {}","lon":{},"lat":{},
"coops":{{"observed":["six_minute","hourly"],"predictions":"any_interval",
"datums_offered":["MHHW","MSL","MLLW"{}],"datums":{{"MHHW":0.2,"MLLW":-0.2{}}}}}}})",
            i == 0 ? "" : ",", gauge_id(i), i, gauge_lon, gauge_lat(i),
            i == without_navd88 ? "" : R"(,"NAVD88")",
            i == without_navd88 ? "" : R"(,"NAVD88":-0.09)");
      });
  return catalog_of<Coops>(mov::test::catalog_text("noaa_coops", stations));
}

/// A station of a run.
struct RunStationAt {
  std::string name;
  double lat = 0.0;
  double lon = gauge_lon;
  /// Its storm is so many hours later than the gauges'.
  double later = 0.0;
  /// How many hours it has values of.
  std::int64_t hours = 121;
};

/// Hourly water levels above `datum` from the begin of five_days at every one
/// of `places`.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> run_at(
    const std::vector<RunStationAt>& places,
    core::VerticalDatum datum = core::VerticalDatum::navd88) {
  const auto hours_to = [](std::int64_t count) {
    return std::views::iota(std::int64_t{0}, count);
  };
  const core::Time start = five_days().begin();
  const auto level = [&hours_to](const RunStationAt& place) -> core::Column {
    return core::to_vector(hours_to(place.hours) |
                           std::views::transform([&place](std::int64_t hour) {
                             return core::finite_or_missing(storm_level(
                                 static_cast<double>(hour) - place.later));
                           }));
  };
  // Stations of one length share their times, as those of a model do.
  auto lengths =
      core::to_vector(places | std::views::transform(&RunStationAt::hours));
  std::ranges::sort(lengths);
  const auto again = std::ranges::unique(lengths);
  lengths.erase(again.begin(), again.end());
  const auto times = [&](std::int64_t count) {
    return core::to_vector(hours_to(count) |
                           std::views::transform([start](std::int64_t hour) {
                             return start + (hour * std::chrono::hours{1});
                           }));
  };
  const auto station = [&lengths](const RunStationAt& place) {
    return core::StationRow{
        .station = {.id = core::StationKey::make(place.name).value(),
                    .name = core::StationText::make(place.name).value(),
                    .location = core::Location::make(
                                    {.lat = place.lat, .lon = place.lon})
                                    .value(),
                    .native = std::nullopt,
                    .source = std::nullopt},
        .axis = static_cast<std::size_t>(std::distance(
            lengths.begin(), std::ranges::find(lengths, place.hours)))};
  };
  auto table = core::StationTable::make(
      {{.meta = core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                                        .unit = core::LengthUnit::meter})
                    .assume_datum(datum)
                    .value(),
        .per_station = core::to_vector(places | std::views::transform(level))}},
      core::to_vector(lengths | std::views::transform(times)),
      core::to_vector(places | std::views::transform(station)));
  REQUIRE(table);
  return std::make_shared<const core::StationTable>(*std::move(table));
}

/// Station `i` of a run, which stands beside gauge `i`.
[[nodiscard]] inline RunStationAt at_gauge(std::size_t i, double later = 0.0) {
  return {.name = std::format("Node {}", i),
          .lat = gauge_lat(i) + 0.0001,
          .later = later};
}

/// The storm as the gauges observed it, hourly in the time that is asked for.
/// Their predictions are answer_every_hour's. Of the hours from `lost` up to
/// `found` there is nothing.
[[nodiscard]] inline FakeResponse storm_with_gap(const HttpRequest& r,
                                                 qint64 lost, qint64 found) {
  if (not asks_for(r, "water_level")) {
    return answer_every_hour(r);
  }
  const QUrlQuery query{r.url};
  const auto time_of = [&query](const QString& name) {
    QDateTime t =
        QDateTime::fromString(query.queryItemValue(name, QUrl::FullyDecoded),
                              QStringLiteral("yyyyMMdd HH:mm"));
    t.setTimeZone(QTimeZone::utc());
    return t.toMSecsSinceEpoch();
  };
  const qint64 begin = time_of(QStringLiteral("begin_date"));
  const qint64 end = time_of(QStringLiteral("end_date"));
  const qint64 start = five_days().begin().time_since_epoch().count();
  constexpr qint64 hour = 3'600'000;
  QStringList rows;
  std::ranges::for_each(
      std::views::iota(qint64{0}, qint64{121}), [&](qint64 i) {
        const qint64 at = start + (i * hour);
        const bool is_lost = i >= lost and i < found;
        if (at >= begin and at <= end and not is_lost) {
          rows << QStringLiteral(
                      R"({"t":"%1","v":"%2","s":"0","f":"0,0,0,0","q":"v"})")
                      .arg(QDateTime::fromMSecsSinceEpoch(at, QTimeZone::utc())
                               .toString(QStringLiteral("yyyy-MM-dd HH:mm")))
                      .arg(storm_level(static_cast<double>(i)), 0, 'f', 3);
        }
      });
  return rows.isEmpty()
             ? no_data()
             : mov::test::providers::json(
                   QStringLiteral(R"({"metadata":{"id":"%1"},"data":[%2]})")
                       .arg(query.queryItemValue(QStringLiteral("station")),
                            rows.join(QLatin1Char(',')))
                       .toUtf8());
}

/// All of the storm.
[[nodiscard]] inline FakeResponse storm_asked_for(const HttpRequest& r) {
  return storm_with_gap(r, 0, 0);
}

/// Whether `r` asks gauge `i`.
[[nodiscard]] inline bool asks_gauge(const HttpRequest& r, std::size_t i) {
  return r.url.toString().contains(QString::fromStdString(gauge_id(i)));
}

/// "Compare all stations" over the run "Coast", with what it stands on.
struct AllStationsRig : CardRig {
  using Table = mov::app::AllStationsTable;

  /// A run with a station at each of `places`, and `gauges` gauges.
  explicit AllStationsRig(
      const std::vector<RunStationAt>& places, std::size_t gauges,
      mov::test::providers::FakeTransport::Script script = storm_asked_for,
      std::optional<std::size_t> without_navd88 = {},
      core::VerticalDatum run_datum = core::VerticalDatum::navd88)
      : CardRig{std::move(script)} {
    layers.install<Coops>(layer_of<Coops>(many_gauges(gauges, without_navd88)));
    coast =
        add_run(projects, run_at(places, run_datum), QStringLiteral("Coast"));
  }

  /// Opens the dialog, and waits for the plan.
  void open() {
    all.open(coast);
    REQUIRE(all.active());
    REQUIRE(planned());
  }
  [[nodiscard]] bool planned() {
    return until([this] {
      return all.subtitle().contains(QStringLiteral("stations")) and
             (all.canStart() or not all.emptyText().isEmpty() or
              all.table()->count() > 0);
    });
  }
  /// Until what the pool has to do, a plan too, is done and has been taken.
  void wait_for_the_pool() {
    REQUIRE(until([] {
      return QThreadPool::globalInstance()->activeThreadCount() == 0;
    }));
    take_turns(2);
  }
  void take_turns(int count) {
    int turns = 0;
    REQUIRE(until([&] { return ++turns > count; }));
  }
  /// Starts, and waits for the end.
  void compare() {
    REQUIRE(until([this] { return all.canStart(); }));
    all.start();
    REQUIRE(all.running());
    REQUIRE(until([this] { return not all.running(); }));
  }
  /// The same of `is`, where the job tells of what came.
  [[nodiscard]] bool until_told(const std::function<bool()>& is) {
    return until([this, &is] {
      time.advance(mov::app::AllStationsJob::news_interval);
      return is();
    });
  }
  /// What `role` has in the row of `gauge`.
  [[nodiscard]] QString text(const QString& gauge, int role) {
    const int row = row_of(gauge);
    return all.table()->data(all.table()->index(row), role).toString();
  }
  [[nodiscard]] int row_of(const QString& gauge) {
    const auto rows = std::views::iota(0, all.table()->count());
    const auto found = std::ranges::find_if(
        rows, [&](int row) { return all.table()->at(row)->gauge == gauge; });
    REQUIRE(found != rows.end());
    return *found;
  }
  /// The gauges in the order shown.
  [[nodiscard]] QStringList gauges_shown() {
    QStringList names;
    std::ranges::transform(
        std::views::iota(0, all.table()->count()), std::back_inserter(names),
        [this](int row) { return all.table()->at(row)->gauge; });
    return names;
  }
  /// The cells of the file that is proposed, by line.
  [[nodiscard]] std::vector<QStringList> saved_file() {
    const QUrl proposed = all.proposeStatistics();
    REQUIRE(not proposed.isEmpty());
    CHECK(proposed.fileName() == QStringLiteral("statistics-Coast.csv"));
    const std::filesystem::path file = dir / "statistics.csv";
    saver.saveTo(url_of(file));
    REQUIRE(until([this] { return not saver.busy(); }));
    return csv_cells(file);
  }

  ScratchDir dir;
  mov::app::NotificationListModel toasts{time};
  mov::app::NetcdfQueue queue;
  QThreadPool image_pool;
  mov::app::FileSaver saver{
      mov::app::FileSaverServices{.netcdf = queue,
                                  .image_pool = image_pool,
                                  .toasts = toasts,
                                  .clock = time,
                                  .timers = time}};
  view::LayerId coast = run;
  mov::app::AllStations all{{.pairs = pairs,
                             .query = query,
                             .display = display,
                             .selection = selection,
                             .saved = saved,
                             .saver = saver,
                             .stations = {.catalogs = layers,
                                          .projects = projects,
                                          .answers = &saved},
                             .providers = providers.refs(),
                             .clock = time,
                             .timers = time}};
};

}  // namespace mov::test::app
