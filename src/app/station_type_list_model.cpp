// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/station_type_list_model.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/view/in_view.hpp"
#include "mov/view/network_rows.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString text(std::string_view s) {
  return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

constexpr int row_count = static_cast<int>(view::network_rows.size());

}  // namespace

std::size_t network_index(core::DataSource source) noexcept {
  const auto found = std::ranges::find(view::network_table, source,
                                       &view::NetworkInfo::source);
  return static_cast<std::size_t>(
      std::distance(view::network_table.begin(), found));
}

StationTypeListModel::StationTypeListModel(core::TypeSet shown,
                                           EditShown on_edit, QObject* parent)
    : QAbstractListModel{parent}, shown_{shown}, on_edit_{std::move(on_edit)} {}

StationTypeListModel::~StationTypeListModel() = default;

StationTypeListModel::Values StationTypeListModel::values(
    const view::NetworkRow& row) const {
  const std::optional<view::InViewCounts>& counts =
      counts_[network_index(row.source)];
  if (row.type) {
    return Values{.shown = shown_.contains(*row.type),
                  .partly_shown = false,
                  .in_view = counts.transform([&](const view::InViewCounts& c) {
                    return c.of(*row.type);
                  })};
  }
  const view::Coverage coverage = view::coverage(shown_, row.source);
  return Values{.shown = coverage == view::Coverage::all,
                .partly_shown = coverage == view::Coverage::some,
                .in_view = counts.transform(
                    [](const view::InViewCounts& c) { return c.drawn; })};
}

void StationTypeListModel::update(core::TypeSet shown,
                                  const NetworkCounts& counts) {
  std::array<Values, view::network_rows.size()> before{};
  std::ranges::transform(
      view::network_rows, before.begin(),
      [this](const view::NetworkRow& r) { return values(r); });
  shown_ = shown;
  counts_ = counts;
  for (int i = 0; i < row_count; ++i) {
    const auto at = static_cast<std::size_t>(i);
    const Values& was = before[at];
    const Values now = values(view::network_rows[at]);
    QList<int> roles;
    if (now.shown != was.shown) {
      roles.push_back(ShownRole);
    }
    if (now.partly_shown != was.partly_shown) {
      roles.push_back(PartlyShownRole);
    }
    if (now.in_view != was.in_view) {
      roles.push_back(InViewRole);
    }
    if (now.in_view.has_value() != was.in_view.has_value()) {
      roles.push_back(CountKnownRole);
    }
    if (not roles.isEmpty()) {
      const QModelIndex changed = index(i);
      Q_EMIT dataChanged(changed, changed, roles);
    }
  }
}

void StationTypeListModel::setShown(int row, bool on) {
  if (row < 0 or row >= row_count) {
    return;
  }
  on_edit_(view::toggled(
      shown_, view::network_rows[static_cast<std::size_t>(row)], on));
}

int StationTypeListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : row_count;
}

QVariant StationTypeListModel::data(const QModelIndex& index, int role) const {
  if (not checkIndex(index, CheckIndexOption::IndexIsValid |
                                CheckIndexOption::ParentIsInvalid)) {
    return {};
  }
  const view::NetworkRow& row =
      view::network_rows[static_cast<std::size_t>(index.row())];
  switch (role) {
    case ProviderRole:
      return text(core::to_token(row.source));
    case TypeRole:
      return row.type ? text(core::to_token(*row.type)) : QString{};
    case LabelRole:
      return text(view::label(row));
    case IsProviderRole:
      return not row.type.has_value();
    case ShownRole:
      return values(row).shown;
    case PartlyShownRole:
      return values(row).partly_shown;
    case InViewRole: {
      const auto in_view = values(row).in_view;
      // A count is at most the catalog's size, far below INT_MAX.
      return in_view ? QVariant{static_cast<int>(*in_view)} : QVariant{};
    }
    case CountKnownRole:
      return values(row).in_view.has_value();
    default:
      return {};
  }
}

QHash<int, QByteArray> StationTypeListModel::roleNames() const {
  return {{ProviderRole, "provider"}, {TypeRole, "type"},
          {LabelRole, "label"},       {IsProviderRole, "isProvider"},
          {ShownRole, "shown"},       {PartlyShownRole, "partlyShown"},
          {InViewRole, "inView"},     {CountKnownRole, "countKnown"}};
}

}  // namespace mov::app
