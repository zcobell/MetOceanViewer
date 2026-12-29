// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/station_choices.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/list_row.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString detail_of(const StationChoice& row) {
  if (row.facts.from_project()) {
    return QStringLiteral("%1 · project station").arg(row.facts.label);
  }
  const QString which =
      QStringLiteral("%1 %2").arg(row.facts.label, row.facts.id);
  return row.types.isEmpty() ? which
                             : QStringLiteral("%1 · %2").arg(which, row.types);
}

[[nodiscard]] QString spoken_name(const StationFacts& facts) {
  return facts.name == facts.id
             ? facts.name
             : QStringLiteral("%1, %2").arg(facts.name, facts.id);
}

[[nodiscard]] QString spoken_detail(const StationChoice& row) {
  const QString kind =
      row.facts.from_project() ? QStringLiteral("project station") : row.types;
  const QString what =
      kind.isEmpty() ? row.facts.label
                     : QStringLiteral("%1, %2").arg(row.facts.label, kind);
  return row.slot ? QStringLiteral("%1, compared as %2")
                        .arg(what, letter_of(*row.slot))
                  : what;
}

}  // namespace

StationChoices::StationChoices(StationSources sources,
                               const Selection& selection,
                               const CompareSet& compared, QObject* parent)
    : QAbstractListModel{parent},
      sources_{sources},
      selection_{selection},
      set_{compared} {
  QObject::connect(&selection_, &Selection::changed, this,
                   &StationChoices::update_marks);
  QObject::connect(&set_, &CompareSet::added, this,
                   &StationChoices::update_marks);
  QObject::connect(&set_, &CompareSet::removed, this,
                   &StationChoices::update_marks);
}

StationChoices::~StationChoices() = default;

void StationChoices::show(const std::vector<view::StationRef>& stations) {
  std::vector<StationChoice> rows = core::to_vector(
      stations | std::views::transform([this](const view::StationRef& ref) {
        return StationChoice{.ref = ref,
                             .facts = facts_of(sources_, ref),
                             .types = types_text(sources_, ref),
                             .slot = set_.slot_of(ref),
                             .selected = selection_.station() == ref};
      }));
  if (rows == rows_) {
    return;
  }
  beginResetModel();
  rows_ = std::move(rows);
  endResetModel();
  Q_EMIT rowsChanged();
  Q_EMIT marksChanged();
}

void StationChoices::update_marks() {
  const auto marked = [this](StationChoice row) {
    row.slot = set_.slot_of(row.ref);
    row.selected = selection_.station() == row.ref;
    return row;
  };
  std::vector<StationChoice> rows =
      core::to_vector(rows_ | std::views::transform(marked));
  if (rows == rows_) {
    return;
  }
  rows_ = std::move(rows);
  Q_EMIT dataChanged(index(0), index(count() - 1));
  Q_EMIT marksChanged();
}

bool StationChoices::contains(const view::StationRef& station) const {
  return std::ranges::contains(rows_, station, &StationChoice::ref);
}

std::optional<view::StationRef> StationChoices::station_at(int row) const {
  return row >= 0 and row < count()
             ? std::optional{rows_[static_cast<std::size_t>(row)].ref}
             : std::nullopt;
}

int StationChoices::selectedRow() const {
  const auto selected = std::ranges::find_if(rows_, &StationChoice::selected);
  return selected == rows_.end()
             ? -1
             : static_cast<int>(std::distance(rows_.begin(), selected));
}

int StationChoices::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : count();
}

QVariant StationChoices::data(const QModelIndex& index, int role) const {
  if (not is_row_of(*this, index)) {
    return {};
  }
  const StationChoice& row = rows_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case NameRole:
      return row.facts.name;
    case SourceRole:
      return row.facts.token;
    case LayerColorRole:
      return QVariant::fromValue(row.facts.layer_color());
    case NetworkRole:
      return row.facts.label;
    case DetailRole:
      return detail_of(row);
    case SelectedRole:
      return row.selected;
    case MarkRole:
      return QVariant::fromValue(row.slot ? ChartColor{*row.slot}
                                          : ChartColor{});
    case SpokenNameRole:
      return spoken_name(row.facts);
    case SpokenDetailRole:
      return spoken_detail(row);
    default:
      return {};
  }
}

QHash<int, QByteArray> StationChoices::roleNames() const {
  return {{NameRole, "name"},
          {SourceRole, "source"},
          {LayerColorRole, "layerColor"},
          {NetworkRole, "network"},
          {DetailRole, "detail"},
          {SelectedRole, "selected"},
          {MarkRole, "mark"},
          {SpokenNameRole, "spokenName"},
          {SpokenDetailRole, "spokenDetail"}};
}

}  // namespace mov::app
