// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The table of all stations of a run (mov/app/all_stations_table.hpp): its
// order, and what a row says.

#include <QString>
#include <QStringList>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/all_stations_table.hpp"

namespace {

using mov::app::AllStationsTable;
using mov::app::PairRow;
using Column = AllStationsTable::Column;

[[nodiscard]] PairRow measured(const char* gauge, double distance, double rmse,
                               std::optional<double> peak = {}) {
  return {
      .gauge = QString::fromLatin1(gauge),
      .distance_m = distance,
      .state = PairRow::Numbers{
          .measures = {.count = 7,
                       .bias = -rmse,
                       .rmse = rmse,
                       .r_squared = 0.5,
                       .peak = peak},
          .texts = {.count = QStringLiteral("7"),
                    .bias = QStringLiteral("−0.1 m"),
                    .rmse = QStringLiteral("0.1 m"),
                    .r_squared = QStringLiteral("0.50"),
                    .peak = std::unexpected{QStringLiteral("not observed")}},
          .note = {}}};
}
[[nodiscard]] PairRow refused(const char* gauge, double distance) {
  return {.gauge = QString::fromLatin1(gauge),
          .distance_m = distance,
          .distance = QStringLiteral("9 m"),
          .state = PairRow::Why{
              .reason = QStringLiteral("The run has nothing in this time.")}};
}
[[nodiscard]] PairRow waiting(const char* gauge, double distance) {
  return {.gauge = QString::fromLatin1(gauge), .distance_m = distance};
}

[[nodiscard]] QStringList order(const AllStationsTable& table) {
  QStringList names;
  std::ranges::transform(std::views::iota(0, table.count()),
                         std::back_inserter(names),
                         [&table](int row) { return table.at(row)->gauge; });
  return names;
}
[[nodiscard]] QStringList names(const char* text) {
  return QString::fromLatin1(text).split(QLatin1Char(' '));
}

}  // namespace

TEST_CASE("rows without numbers stand last in every order",
          "[app][all_stations]") {
  AllStationsTable table;
  table.reset({refused("z", 9), measured("b", 3, 0.2), waiting("y", 8),
               measured("a", 4, 0.3, 0.1), refused("x", 7),
               measured("c", 2, 0.1, -0.4)});
  CHECK(table.sortColumn() == Column::Rmse);
  CHECK(table.descending());
  CHECK(order(table) == names("a b c y z x"));
  table.sortBy(Column::Rmse);
  CHECK(not table.descending());
  CHECK(order(table) == names("c b a y z x"));
  table.sortBy(Column::Gauge);
  CHECK(not table.descending());
  CHECK(order(table) == names("a b c y x z"));
  table.sortBy(Column::Gauge);
  CHECK(order(table) == names("c b a y z x"));
  table.sortBy(Column::Distance);
  CHECK(order(table) == names("c b a y x z"));
  // A peak that is not known stands after those that are, either way.
  table.sortBy(Column::Peak);
  CHECK(order(table) == names("a c b y z x"));
  table.sortBy(Column::Peak);
  CHECK(order(table) == names("c a b y z x"));
}

TEST_CASE("a row that gets its numbers moves to its place",
          "[app][all_stations]") {
  AllStationsTable table;
  table.reset({waiting("a", 1), measured("b", 2, 0.2), waiting("c", 3)});
  CHECK(order(table) == names("b a c"));
  CHECK(table.placeAt(1) == 0);
  QStringList told;
  QObject::connect(&table, &AllStationsTable::aboutToSort, &table,
                   [&] { told << QString::number(table.placeAt(1)); });
  QObject::connect(&table, &AllStationsTable::sorted, &table,
                   [&] { told << QString::number(table.rowOf(0)); });
  std::vector<AllStationsTable::Change> changes;
  changes.push_back({.place = 0, .row = measured("a", 1, 0.9)});
  table.update(std::move(changes));
  CHECK(order(table) == names("a b c"));
  CHECK(told == names("0 0"));
  CHECK(table.placeAt(3) == -1);
  CHECK(table.placeAt(-1) == -1);
  CHECK(table.rowOf(9) == -1);
  CHECK(table.at(3) == nullptr);
}

TEST_CASE("a row in one sentence", "[app][all_stations]") {
  AllStationsTable table;
  table.reset({measured("Mobile", 3, 0.1), refused("Grand Isle", 9),
               waiting("Pilottown", 1)});
  const auto sentence = [&table](int row) {
    return table.data(table.index(row), AllStationsTable::SentenceRole)
        .toString();
  };
  CHECK(sentence(0).endsWith(
      QString::fromUtf8("7 matched times, bias −0.1 m, RMSE 0.1 m, "
                        "R² 0.50, peak not observed")));
  CHECK(sentence(1).endsWith(QStringLiteral(" away: Not compared yet.")));
  CHECK(sentence(2) ==
        QStringLiteral(
            "Grand Isle, 9 m away: The run has nothing in this time."));
}
