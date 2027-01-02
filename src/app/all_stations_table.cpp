// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/all_stations_table.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/comparison_words.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/to_vector.hpp"

namespace mov::app {

namespace {

using Column = AllStationsTable::Column;

/// Whether `a` stands before `b`; the other way round when `descending`.
template <class T>
[[nodiscard]] bool before(const T& a, const T& b, bool descending) {
  return descending ? b < a : a < b;
}

/// The same of what a row can be without: then it stands last, either way.
[[nodiscard]] bool before_if_known(const std::optional<double>& a,
                                   const std::optional<double>& b,
                                   bool descending) {
  return a and b ? before(*a, *b, descending) : a.has_value() > b.has_value();
}

/// Of rows with numbers.
[[nodiscard]] bool measures_before(const PairRow::Measures& a,
                                   const PairRow::Measures& b, Column column,
                                   bool descending) {
  switch (column) {
    case Column::Matched:
      return before(a.count, b.count, descending);
    case Column::Bias:
      return before(a.bias, b.bias, descending);
    case Column::Rmse:
      return before(a.rmse, b.rmse, descending);
    case Column::RSquared:
      return before_if_known(a.r_squared, b.r_squared, descending);
    case Column::Peak:
      return before_if_known(a.peak, b.peak, descending);
    case Column::Gauge:
    case Column::Id:
    case Column::Distance:
      return false;
  }
  std::unreachable();  // the switch is total
}

[[nodiscard]] const PairRow::Numbers* numbers_in(const PairRow& row) {
  return std::get_if<PairRow::Numbers>(&row.state);
}

[[nodiscard]] bool stands_before(const PairRow& a, const PairRow& b,
                                 Column column, bool descending) {
  if (a.state.index() != b.state.index()) {
    return a.state.index() < b.state.index();
  }
  switch (column) {
    case Column::Gauge: {
      const int order = a.gauge.compare(b.gauge, Qt::CaseInsensitive);
      return before(order, 0, descending);
    }
    case Column::Id:
      return before(a.id, b.id, descending);
    case Column::Distance:
      return before(a.distance_m, b.distance_m, descending);
    default: {
      const PairRow::Numbers* const one = numbers_in(a);
      const PairRow::Numbers* const other = numbers_in(b);
      return one != nullptr and other != nullptr and
             measures_before(one->measures, other->measures, column,
                             descending);
    }
  }
}

[[nodiscard]] bool starts_with_least(Column column) {
  return column == Column::Gauge or column == Column::Id or
         column == Column::Distance;
}

/// "1,677 matched times, bias −0.13 m, RMSE 0.21 m, R² 0.89, peak −0.24 m,
/// within 30 min".
[[nodiscard]] QString in_words(const comparison_words::MeasureTexts& texts) {
  QStringList parts{QStringLiteral("%1 matched times").arg(texts.count),
                    QStringLiteral("bias %1").arg(texts.bias),
                    QStringLiteral("RMSE %1").arg(texts.rmse),
                    QStringLiteral("R² %1").arg(texts.r_squared),
                    QStringLiteral("peak %1").arg(
                        texts.peak ? texts.peak->height : texts.peak.error())};
  if (texts.peak) {
    parts << texts.peak->timing;
  }
  return parts.join(QStringLiteral(", "));
}

/// "Shell Beach, 31 m away: 1,677 matched times, …".
[[nodiscard]] QString sentence(const PairRow& row) {
  return QStringLiteral("%1, %2 away: %3")
      .arg(row.gauge, row.distance,
           std::visit(core::Overloaded{
                          [](const PairRow::Numbers& numbers) {
                            return in_words(numbers.texts);
                          },
                          [](PairRow::Waiting) { return waiting_words(); },
                          [](const PairRow::Why& why) { return why.reason; }},
                      row.state));
}

/// What stands in the place of the numbers; empty where there are some.
[[nodiscard]] QString in_their_place(const PairRow& row) {
  return std::visit(
      core::Overloaded{[](const PairRow::Numbers&) { return QString{}; },
                       [](PairRow::Waiting) { return QStringLiteral("…"); },
                       [](const PairRow::Why& why) { return why.reason; }},
      row.state);
}

/// The roles of a row with numbers.
[[nodiscard]] QVariant number(const PairRow& row,
                              const PairRow::Numbers& numbers, int role) {
  const comparison_words::MeasureTexts& texts = numbers.texts;
  switch (role) {
    case AllStationsTable::NoteRole:
      return numbers.note.isEmpty()
                 ? QString{}
                 : QStringLiteral("%1: %2").arg(row.gauge, numbers.note);
    case AllStationsTable::MatchedRole:
      return texts.count;
    case AllStationsTable::BiasRole:
      return texts.bias;
    case AllStationsTable::RmseRole:
      return texts.rmse;
    case AllStationsTable::RSquaredRole:
      return texts.r_squared;
    case AllStationsTable::PeakRole:
      return texts.peak ? texts.peak->height : texts.peak.error();
    case AllStationsTable::PeakTimingRole:
      return texts.peak ? texts.peak->timing : QString{};
    case AllStationsTable::PeakKnownRole:
      return texts.peak.has_value();
    default:
      return {};
  }
}

/// What number() gives where there are none: of the same type.
[[nodiscard]] QVariant no_number(int role) {
  return role == AllStationsTable::PeakKnownRole ? QVariant{false}
                                                 : QVariant{QString{}};
}

}  // namespace

QString waiting_words() { return QStringLiteral("Not compared yet."); }

AllStationsTable::AllStationsTable(QObject* parent)
    : QAbstractListModel{parent} {}

AllStationsTable::~AllStationsTable() = default;

void AllStationsTable::reset(std::vector<PairRow> rows) {
  const bool other_count = rows.size() != rows_.size();
  beginResetModel();
  rows_ = std::move(rows);
  order_ = core::to_vector(std::views::iota(std::size_t{0}, rows_.size()));
  put_in_order();
  endResetModel();
  if (other_count) {
    Q_EMIT countChanged();
  }
}

void AllStationsTable::update(std::vector<Change> changes) {
  if (changes.empty()) {
    return;
  }
  Q_EMIT aboutToSort();
  std::ranges::for_each(changes, [this](Change& change) {
    rows_[change.place] = std::move(change.row);
  });
  put_in_order();
  Q_EMIT dataChanged(index(0), index(count() - 1));
  Q_EMIT sorted();
}

void AllStationsTable::sortBy(Column column) {
  descending_ =
      column == column_ ? not descending_ : not starts_with_least(column);
  column_ = column;
  Q_EMIT aboutToSort();
  put_in_order();
  if (count() > 0) {
    Q_EMIT dataChanged(index(0), index(count() - 1));
  }
  Q_EMIT sorted();
  Q_EMIT orderChanged();
}

void AllStationsTable::put_in_order() {
  // Equal ones in the order of the run, whatever they were sorted by before.
  std::ranges::sort(order_, [this](std::size_t a, std::size_t b) {
    if (stands_before(rows_[a], rows_[b], column_, descending_)) {
      return true;
    }
    return a < b and
           not stands_before(rows_[b], rows_[a], column_, descending_);
  });
}

int AllStationsTable::placeAt(int row) const {
  return row >= 0 and row < count()
             ? static_cast<int>(order_[static_cast<std::size_t>(row)])
             : -1;
}

int AllStationsTable::rowOf(int place) const {
  const auto found =
      place >= 0 ? std::ranges::find(order_, static_cast<std::size_t>(place))
                 : order_.end();
  return found != order_.end()
             ? static_cast<int>(std::distance(order_.begin(), found))
             : -1;
}

const PairRow* AllStationsTable::at(int row) const noexcept {
  return row >= 0 and row < count()
             ? &rows_[order_[static_cast<std::size_t>(row)]]
             : nullptr;
}

int AllStationsTable::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : count();
}

QVariant AllStationsTable::data(const QModelIndex& index, int role) const {
  const PairRow* const row = at(index.row());
  if (row == nullptr) {
    return {};
  }
  switch (role) {
    case GaugeRole:
      return row->gauge;
    case StationIdRole:
      return row->id;
    case TokenRole:
      return row->token;
    case LayerColorRole:
      return QVariant::fromValue(row->layer_color);
    case DistanceRole:
      return row->distance;
    case WaitingRole:
      return std::holds_alternative<PairRow::Waiting>(row->state);
    case HasNumbersRole:
      return numbers_in(*row) != nullptr;
    case ReasonRole:
      return in_their_place(*row);
    case WayOutRole: {
      const auto* const why = std::get_if<PairRow::Why>(&row->state);
      return why != nullptr ? why->way_out_text : QString{};
    }
    case SentenceRole:
      return sentence(*row);
    default: {
      const PairRow::Numbers* const numbers = numbers_in(*row);
      return numbers != nullptr ? number(*row, *numbers, role)
                                : no_number(role);
    }
  }
}

QHash<int, QByteArray> AllStationsTable::roleNames() const {
  return {{GaugeRole, "gauge"},
          {StationIdRole, "stationId"},
          {TokenRole, "token"},
          {LayerColorRole, "layerColor"},
          {DistanceRole, "distance"},
          {WaitingRole, "waiting"},
          {HasNumbersRole, "hasNumbers"},
          {MatchedRole, "matched"},
          {BiasRole, "bias"},
          {RmseRole, "rmse"},
          {RSquaredRole, "rSquared"},
          {PeakRole, "peak"},
          {PeakTimingRole, "peakTiming"},
          {PeakKnownRole, "peakKnown"},
          {NoteRole, "note"},
          {ReasonRole, "reason"},
          {WayOutRole, "wayOut"},
          {SentenceRole, "sentence"}};
}

}  // namespace mov::app
