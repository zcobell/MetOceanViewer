// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/station_choices.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QLocale>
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
#include <variant>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_words.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/list_row.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString detail_of(const StationFacts& facts,
                                const QString& types) {
  if (facts.from_project()) {
    return QStringLiteral("%1 · project station").arg(facts.label);
  }
  const QString which = QStringLiteral("%1 %2").arg(facts.label, facts.id);
  return types.isEmpty() ? which : QStringLiteral("%1 · %2").arg(which, types);
}

[[nodiscard]] QString spoken_name(const StationFacts& facts) {
  return facts.name == facts.id
             ? facts.name
             : QStringLiteral("%1, %2").arg(facts.name, facts.id);
}

[[nodiscard]] QString spoken_detail(const StationFacts& facts,
                                    const QString& types) {
  const QString kind =
      facts.from_project() ? QStringLiteral("project station") : types;
  return kind.isEmpty() ? facts.label
                        : QStringLiteral("%1, %2").arg(facts.label, kind);
}

[[nodiscard]] StationChoice choice_of_station(StationSources sources,
                                              const view::StationRef& ref) {
  const StationFacts facts = facts_of(sources, ref);
  const QString types = types_text(sources, ref);
  return {.what = ref,
          .at = facts.at,
          .name = facts.name,
          .source = facts.token,
          .layer_color = facts.layer_color(),
          .detail = detail_of(facts, types),
          .spoken_name = spoken_name(facts),
          .spoken_detail = spoken_detail(facts, types)};
}

/// "Mark 74 · +0.55 m" of "ivan_marks.csv · high-water mark". Without a layer
/// that holds it, a row without words.
[[nodiscard]] StationChoice choice_of_mark(const ProjectLayerListModel& layers,
                                           const view::HwmRef& ref) {
  const std::optional<HwmAt> found = layers.mark(ref);
  const ProjectLayer* const layer = layers.find(ref.layer);
  if (not found or layer == nullptr) {
    return {.what = ref};
  }
  const QString label = hwm_words::label(QLocale{}, ref.mark, *found->mark,
                                         core::units_of(layers.units()).length);
  return {
      .what = ref,
      .at = found->mark->location,
      .name = label,
      .hwm_class = HwmClass{found->category},
      .detail = QStringLiteral("%1 · high-water mark").arg(layer->name),
      .spoken_name = label,
      .spoken_detail = QStringLiteral("%1, high-water mark").arg(layer->name)};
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

StationChoice StationChoices::choice_of(const view::Selected& what) const {
  StationChoice choice = std::visit(
      core::Overloaded{[this](const view::StationRef& station) {
                         return choice_of_station(sources_, station);
                       },
                       [this](const view::HwmRef& mark) {
                         return choice_of_mark(sources_.projects, mark);
                       }},
      what);
  follow_choice(choice);
  return choice;
}

void StationChoices::follow_choice(StationChoice& choice) const {
  choice.slot = view::selected_station(choice.what)
                    .and_then([this](const view::StationRef& station) {
                      return set_.slot_of(station);
                    });
  choice.selected = selection_.current() == choice.what;
}

void StationChoices::show(const std::vector<view::Selected>& these) {
  std::vector<StationChoice> rows = core::to_vector(
      these | std::views::transform([this](const view::Selected& what) {
        return choice_of(what);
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
    follow_choice(row);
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

bool StationChoices::contains(const view::Selected& what) const {
  return std::ranges::contains(rows_, what, &StationChoice::what);
}

std::optional<view::Selected> StationChoices::at(int row) const {
  return row >= 0 and row < count()
             ? std::optional{rows_[static_cast<std::size_t>(row)].what}
             : std::nullopt;
}

std::optional<view::StationRef> StationChoices::station_at(int row) const {
  return view::selected_station(at(row));
}

bool StationChoices::anyStation() const {
  return not std::ranges::all_of(rows_, &StationChoice::is_mark);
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
      return row.name;
    case SourceRole:
      return row.source;
    case LayerColorRole:
      return QVariant::fromValue(row.layer_color);
    case IsMarkRole:
      return row.is_mark();
    case HwmClassRole:
      return QVariant::fromValue(row.hwm_class);
    case DetailRole:
      return row.detail;
    case SelectedRole:
      return row.selected;
    case MarkRole:
      return QVariant::fromValue(row.slot ? ChartColor{*row.slot}
                                          : ChartColor{});
    case SpokenNameRole:
      return row.spoken_name;
    case SpokenDetailRole:
      return row.slot ? QStringLiteral("%1, compared as %2")
                            .arg(row.spoken_detail, letter_of(*row.slot))
                      : row.spoken_detail;
    default:
      return {};
  }
}

QHash<int, QByteArray> StationChoices::roleNames() const {
  return {{NameRole, "name"},
          {SourceRole, "source"},
          {LayerColorRole, "layerColor"},
          {IsMarkRole, "isMark"},
          {HwmClassRole, "hwmClass"},
          {DetailRole, "detail"},
          {SelectedRole, "selected"},
          {MarkRole, "mark"},
          {SpokenNameRole, "spokenName"},
          {SpokenDetailRole, "spokenDetail"}};
}

}  // namespace mov::app
