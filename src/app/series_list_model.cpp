// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/series_list_model.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QString>
#include <QVariant>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

#include "mov/app/chart.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/list_row.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/units.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

// ---- SeriesListModel ----

SeriesListModel::SeriesListModel(Chart& chart, QObject* parent)
    : QAbstractListModel{parent}, chart_{&chart} {
  // One reset a content, also when another slot sets content between the two
  // signals or before this one hears of the second.
  const auto begin = [this] {
    if (not std::exchange(resetting_, true)) {
      beginResetModel();
    }
  };
  connect(chart_, &Chart::contentAboutToChange, this, begin);
  connect(chart_, &Chart::contentChanged, this, [this, begin] {
    begin();
    resetting_ = false;
    endResetModel();
  });
  // Every row: which one changed may be of a content replaced since, by
  // another slot of the same signal.
  connect(chart_, &Chart::visibilityChanged, this, [this] {
    if (const int rows = rowCount({}); rows > 0) {
      Q_EMIT dataChanged(index(0), index(rows - 1), {VisibleRole});
    }
  });
}

SeriesListModel::~SeriesListModel() = default;

void SeriesListModel::setVisible(int row, bool visible) {
  chart_->setVisible(row, visible);
}

int SeriesListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0
                          : static_cast<int>(chart_->content().series().size());
}

QVariant SeriesListModel::data(const QModelIndex& index, int role) const {
  if (not is_row_of(*this, index)) {
    return {};
  }
  const auto row = static_cast<std::size_t>(index.row());
  const ChartSeries& shown = chart_->content().series()[row];
  const core::SeriesMeta& meta = shown.series->series().meta();
  switch (role) {
    case LabelRole:
      return full_label(shown);
    case UnitRole:
      return meta.unit() ? to_qstring(core::symbol(*meta.unit())) : QString{};
    case DatumRole:
      return meta.datum() ? to_qstring(core::to_string(*meta.datum()))
                          : QString{};
    case ColorRole:
      return QVariant::fromValue(shown.color);
    case VisibleRole:
      return bool{chart_->visibility()[row]};
    case PatternRole:
      return static_cast<int>(pattern_of(shown));
    default:
      return {};
  }
}

QHash<int, QByteArray> SeriesListModel::roleNames() const {
  return {{LabelRole, "label"},   {UnitRole, "unit"},
          {DatumRole, "datum"},   {ColorRole, "seriesColor"},
          {VisibleRole, "shown"}, {PatternRole, "linePattern"}};
}

// ---- StatListModel ----

StatListModel::StatListModel(QObject* parent) : QAbstractListModel{parent} {}

StatListModel::~StatListModel() = default;

void StatListModel::set(std::shared_ptr<const Displayed> shown,
                        std::optional<Recolored> recolored) {
  if (not shown and not shown_) {
    return;
  }
  beginResetModel();
  shown_ = std::move(shown);
  recolored_ = recolored;
  endResetModel();
}

void StatListModel::recolor(std::optional<Recolored> recolored) {
  if (std::exchange(recolored_, recolored) == recolored) {
    return;
  }
  if (const int rows = rowCount({}); rows > 0) {
    Q_EMIT dataChanged(index(0), index(rows - 1), {ColorRole});
  }
}

int StatListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() or not shown_
             ? 0
             : static_cast<int>(shown_->text().tiles.size());
}

QVariant StatListModel::data(const QModelIndex& index, int role) const {
  if (not is_row_of(*this, index)) {
    return {};
  }
  const StatText& tile =
      shown_->text().tiles[static_cast<std::size_t>(index.row())];
  switch (role) {
    case LabelRole:
      return tile.label;
    case ValueRole:
      return tile.value;
    case WhenRole:
      return tile.when;
    case ColorRole:
      return QVariant::fromValue(recolored_ and tile.color ==
                                                    ChartColor{recolored_->from}
                                     ? recolored_->to
                                     : tile.color);
    default:
      return {};
  }
}

QHash<int, QByteArray> StatListModel::roleNames() const {
  return {{LabelRole, "label"},
          {ValueRole, "value"},
          {WhenRole, "when"},
          {ColorRole, "seriesColor"}};
}

}  // namespace mov::app
