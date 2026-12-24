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
#include <algorithm>
#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/app/displayed.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/units.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}  // namespace

// ---- SeriesListModel ----

SeriesListModel::SeriesListModel(QObject* parent)
    : QAbstractListModel{parent} {}

SeriesListModel::~SeriesListModel() = default;

void SeriesListModel::set(std::shared_ptr<const Displayed> shown,
                          std::vector<bool> visible) {
  if (not shown and not shown_) {
    return;  // empty, and stays so
  }
  const std::span<const view::ShownSeries> after =
      shown ? std::span<const view::ShownSeries>{shown->series().series}
            : std::span<const view::ShownSeries>{};
  if (visible.size() != after.size()) {
    visible.assign(after.size(), false);
    std::ranges::transform(after, visible.begin(), &view::ShownSeries::visible);
  }
  beginResetModel();
  shown_ = std::move(shown);
  visible_ = std::move(visible);
  endResetModel();
}

std::span<const view::ShownSeries> SeriesListModel::series() const noexcept {
  if (not shown_) {
    return {};
  }
  return shown_->series().series;
}

const std::vector<bool>& SeriesListModel::visibility() const noexcept {
  return visible_;
}

void SeriesListModel::setVisible(int row, bool visible) {
  if (row < 0 or static_cast<std::size_t>(row) >= visible_.size()) {
    return;
  }
  const auto at = static_cast<std::size_t>(row);
  if (visible_[at] == visible) {
    return;
  }
  visible_[at] = visible;
  const QModelIndex changed = index(row);
  Q_EMIT dataChanged(changed, changed, {VisibleRole});
}

int SeriesListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(series().size());
}

QVariant SeriesListModel::data(const QModelIndex& index, int role) const {
  if (not checkIndex(index, CheckIndexOption::IndexIsValid |
                                CheckIndexOption::ParentIsInvalid)) {
    return {};
  }
  const auto row = static_cast<std::size_t>(index.row());
  const view::ShownSeries& shown = series()[row];
  const core::SeriesMeta& meta = shown.series().meta();
  switch (role) {
    case LabelRole:
      return to_qstring(view::series_label(shown));
    case QuantityRole:
      return to_qstring(core::token(meta.quantity()));
    case UnitRole:
      return meta.unit() ? to_qstring(core::symbol(*meta.unit())) : QString{};
    case DatumRole:
      return meta.datum() ? to_qstring(core::to_string(*meta.datum()))
                          : QString{};
    case ColorRole:
      return int{shown.color().index};
    case VisibleRole:
      return QVariant{visible_[row]};
    default:
      return {};
  }
}

QHash<int, QByteArray> SeriesListModel::roleNames() const {
  return {{LabelRole, "label"},  {QuantityRole, "quantity"},
          {UnitRole, "unit"},    {DatumRole, "datum"},
          {ColorRole, "swatch"}, {VisibleRole, "shown"}};
}

// ---- StatListModel ----

StatListModel::StatListModel(QObject* parent) : QAbstractListModel{parent} {}

StatListModel::~StatListModel() = default;

void StatListModel::set(std::shared_ptr<const Displayed> shown) {
  if (not shown and not shown_) {
    return;
  }
  beginResetModel();
  shown_ = std::move(shown);
  endResetModel();
}

int StatListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() or not shown_
             ? 0
             : static_cast<int>(shown_->text().tiles.size());
}

QVariant StatListModel::data(const QModelIndex& index, int role) const {
  if (not checkIndex(index, CheckIndexOption::IndexIsValid |
                                CheckIndexOption::ParentIsInvalid)) {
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
    case SwatchRole:
      return tile.swatch;
    default:
      return {};
  }
}

QHash<int, QByteArray> StatListModel::roleNames() const {
  return {{LabelRole, "label"},
          {ValueRole, "value"},
          {WhenRole, "when"},
          {SwatchRole, "swatch"}};
}

}  // namespace mov::app
