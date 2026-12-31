// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/comparison_models.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <cstddef>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/list_row.hpp"
#include "mov/core/to_vector.hpp"

namespace mov::app {

namespace {

/// The places in which two lists of one size differ.
template <class Row>
[[nodiscard]] std::vector<int> changed_places(const std::vector<Row>& was,
                                              const std::vector<Row>& is) {
  return core::to_vector(std::views::iota(0, static_cast<int>(was.size())) |
                         std::views::filter([&](int i) {
                           const auto at = static_cast<std::size_t>(i);
                           return was[at] != is[at];
                         }));
}

/// "Fine mesh against the predicted tide: 1,017 matched times, bias +0.03 m,
/// RMSE 0.07 m, R² 0.99, peak not observed".
[[nodiscard]] QString sentence(const RunRow& row) {
  const QString who = row.against.isEmpty()
                          ? row.name
                          : QStringLiteral("%1 %2").arg(row.name, row.against);
  if (row.waiting) {
    return QStringLiteral("%1: waiting for data").arg(who);
  }
  if (not row.reason.isEmpty()) {
    return QStringLiteral("%1: %2").arg(who, row.reason);
  }
  QStringList parts{QStringLiteral("%1 matched times").arg(row.count),
                    QStringLiteral("bias %1").arg(row.bias),
                    QStringLiteral("RMSE %1").arg(row.rmse),
                    QStringLiteral("R² %1").arg(row.r_squared),
                    QStringLiteral("peak %1").arg(row.peak)};
  if (not row.peak_timing.isEmpty()) {
    parts << row.peak_timing;
  }
  return QStringLiteral("%1: %2").arg(who, parts.join(QStringLiteral(", ")));
}

/// RunRowListModel::SummaryRole.
[[nodiscard]] QString summary(const RunRow& row) {
  if (row.waiting) {
    return QStringLiteral("…");
  }
  return row.reason.isEmpty() ? QStringLiteral("Bias %1 · RMSE %2 · R² %3")
                                    .arg(row.bias, row.rmse, row.r_squared)
                              : row.reason;
}

/// RunRowListModel::PeakSummaryRole.
[[nodiscard]] QString peak_summary(const RunRow& row) {
  if (row.waiting or not row.reason.isEmpty()) {
    return {};
  }
  return row.peak_timing.isEmpty()
             ? QStringLiteral("Peak %1").arg(row.peak)
             : QStringLiteral("Peak %1, %2").arg(row.peak, row.peak_timing);
}

/// `rows` in place of a model's `shown`: as many as before keep their
/// delegates, and `changed` is called for each other one; else `reset` is, with
/// what replaces them all.
template <class Row>
void show_rows(std::vector<Row>& shown, std::vector<Row> rows, auto reset,
               auto changed) {
  if (rows.size() != shown.size()) {
    reset([&] { shown = std::move(rows); });
    return;
  }
  const std::vector<int> places = changed_places(shown, rows);
  shown = std::move(rows);
  std::ranges::for_each(places, changed);
}

/// What the row has of the run's numbers.
[[nodiscard]] QVariant number(const RunRow& row, int role) {
  switch (role) {
    case RunRowListModel::CountRole:
      return row.count;
    case RunRowListModel::BiasRole:
      return row.bias;
    case RunRowListModel::RmseRole:
      return row.rmse;
    case RunRowListModel::RSquaredRole:
      return row.r_squared;
    case RunRowListModel::PeakRole:
      return row.peak;
    case RunRowListModel::PeakTimingRole:
      return row.peak_timing;
    case RunRowListModel::PeakKnownRole:
      return row.peak_known;
    default:
      return {};
  }
}

}  // namespace

// ---- RunRowListModel ----

RunRowListModel::RunRowListModel(QObject* parent)
    : QAbstractListModel{parent} {}

RunRowListModel::~RunRowListModel() = default;

void RunRowListModel::set(std::vector<RunRow> rows) {
  show_rows(
      rows_, std::move(rows),
      [this](const auto& replace) {
        beginResetModel();
        replace();
        endResetModel();
        Q_EMIT countChanged();
      },
      [this](int row) { Q_EMIT dataChanged(index(row), index(row)); });
}

int RunRowListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : count();
}

QVariant RunRowListModel::data(const QModelIndex& index, int role) const {
  if (not is_row_of(*this, index)) {
    return {};
  }
  const RunRow& row = rows_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case NameRole:
      return row.name;
    case ColorRole:
      return QVariant::fromValue(row.color);
    case PatternRole:
      return static_cast<int>(row.pattern);
    case LineRole:
      return row.line;
    case LineShownRole:
      return row.line_shown;
    case AgainstRole:
      return row.against;
    case WaitingRole:
      return row.waiting;
    case ReasonRole:
      return row.reason;
    case WayOutRole:
      return row.way_out;
    case SentenceRole:
      return sentence(row);
    case SummaryRole:
      return summary(row);
    case PeakSummaryRole:
      return peak_summary(row);
    default:
      return number(row, role);
  }
}

QHash<int, QByteArray> RunRowListModel::roleNames() const {
  return {{NameRole, "name"},
          {ColorRole, "seriesColor"},
          {PatternRole, "linePattern"},
          {LineRole, "line"},
          {LineShownRole, "lineShown"},
          {AgainstRole, "against"},
          {WaitingRole, "waiting"},
          {CountRole, "matched"},
          {BiasRole, "bias"},
          {RmseRole, "rmse"},
          {RSquaredRole, "rSquared"},
          {PeakRole, "peak"},
          {PeakTimingRole, "peakTiming"},
          {PeakKnownRole, "peakKnown"},
          {ReasonRole, "reason"},
          {WayOutRole, "wayOut"},
          {SentenceRole, "sentence"},
          {SummaryRole, "summary"},
          {PeakSummaryRole, "peakSummary"}};
}

// ---- MeasureListModel ----

MeasureListModel::MeasureListModel(QObject* parent)
    : QAbstractListModel{parent} {}

MeasureListModel::~MeasureListModel() = default;

void MeasureListModel::set(std::vector<MeasureRow> rows) {
  show_rows(
      rows_, std::move(rows),
      [this](const auto& replace) {
        beginResetModel();
        replace();
        endResetModel();
        Q_EMIT countChanged();
      },
      [this](int row) { Q_EMIT dataChanged(index(row), index(row)); });
}

int MeasureListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : count();
}

QVariant MeasureListModel::data(const QModelIndex& index, int role) const {
  if (not is_row_of(*this, index)) {
    return {};
  }
  const MeasureRow& row = rows_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case NameRole:
      return row.name;
    case MeaningRole:
      return row.meaning;
    case ValuesRole:
      return row.values;
    case KnownRole:
      return QVariant::fromValue(row.known);
    default:
      return {};
  }
}

QHash<int, QByteArray> MeasureListModel::roleNames() const {
  return {{NameRole, "name"},
          {MeaningRole, "meaning"},
          {ValuesRole, "values"},
          {KnownRole, "known"}};
}

}  // namespace mov::app
