// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_panel.hpp"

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

#include "mov/app/chart_content.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/list_row.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

ComparePanel::ComparePanel(CompareSet& set, const Selection& selection,
                           StationSources sources, QObject* parent)
    : QAbstractListModel{parent},
      set_{&set},
      selection_{&selection},
      sources_{sources} {
  for (std::size_t i = 0; i < view::CompareSlot::count; ++i) {
    const auto slot = view::CompareSlot::make(i);
    if (const auto& member = set.members()[i]; slot and member) {
      rows_.push_back({.id = member->id,
                       .slot = *slot,
                       .station = view::station_of(member->choice)});
    }
  }
  QObject::connect(set_, &CompareSet::added, this, &ComparePanel::on_added);
  QObject::connect(set_, &CompareSet::removed, this, &ComparePanel::on_removed);
  QObject::connect(set_, &CompareSet::shownChanged, this,
                   &ComparePanel::on_shown_changed);
  QObject::connect(selection_, &Selection::changed, this,
                   &ComparePanel::tell_candidate);
  QObject::connect(&sources_.catalogs, &StationLayers::installed, this,
                   &ComparePanel::on_catalog_installed);
}

ComparePanel::~ComparePanel() = default;

// ---- The rows ----

int ComparePanel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : count();
}

QVariant ComparePanel::data(const QModelIndex& index, int role) const {
  if (not is_row_of(*this, index)) {
    return {};
  }
  const Row& row = rows_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case ColorRole:
      return static_cast<int>(row.slot.index());
    case LetterRole:
      return letter_of(row.slot);
    case NameRole:
      return facts_of(sources_, row.station).name;
    case SourceNameRole:
      return facts_of(sources_, row.station).label;
    case ShownRole: {
      const Member* const member = set_->find(row.id);
      return member != nullptr ? QVariant{member->shown} : QVariant{};
    }
    default:
      return {};
  }
}

QHash<int, QByteArray> ComparePanel::roleNames() const {
  return {{ColorRole, "swatch"},
          {LetterRole, "letter"},
          {NameRole, "name"},
          {SourceNameRole, "sourceName"},
          {ShownRole, "shown"}};
}

const ComparePanel::Row* ComparePanel::at(int row) const noexcept {
  return row >= 0 and row < count() ? &rows_[static_cast<std::size_t>(row)]
                                    : nullptr;
}

void ComparePanel::remove(int row) {
  if (const Row* const asked = at(row)) {
    set_->remove(asked->id);
  }
}

void ComparePanel::setShown(int row, bool shown) {
  if (const Row* const asked = at(row)) {
    set_->set_shown(asked->id, shown);
  }
}

void ComparePanel::on_added(const Member& member, view::CompareSlot slot) {
  const auto after = std::ranges::lower_bound(rows_, slot, {}, &Row::slot);
  const auto row = static_cast<int>(std::distance(rows_.begin(), after));
  beginInsertRows({}, row, row);
  rows_.insert(after, Row{.id = member.id,
                          .slot = slot,
                          .station = view::station_of(member.choice)});
  endInsertRows();
  Q_EMIT countChanged();
  tell_candidate();
}

void ComparePanel::on_removed(const Member& member) {
  const auto gone = std::ranges::find(rows_, member.id, &Row::id);
  const auto row = static_cast<int>(std::distance(rows_.begin(), gone));
  beginRemoveRows({}, row, row);
  rows_.erase(gone);
  endRemoveRows();
  Q_EMIT countChanged();
  tell_candidate();
}

void ComparePanel::on_shown_changed(MemberId id) {
  const auto found = std::ranges::find(rows_, id, &Row::id);
  const QModelIndex changed =
      index(static_cast<int>(std::distance(rows_.begin(), found)));
  Q_EMIT dataChanged(changed, changed, {ShownRole});
}

void ComparePanel::on_catalog_installed() {
  if (count() > 0) {
    Q_EMIT dataChanged(index(0), index(count() - 1), {NameRole});
  }
  tell_candidate();
}

// ---- The mode and the candidate ----

void ComparePanel::setComparing(bool comparing) {
  if (comparing_ == comparing) {
    return;
  }
  comparing_ = comparing;
  Q_EMIT comparingChanged();
  Q_EMIT candidateChanged();
}

void ComparePanel::tell_candidate() {
  if (comparing_) {
    Q_EMIT candidateChanged();
  }
}

std::optional<Candidate> ComparePanel::candidate() const {
  const std::optional<view::StationRef>& selected = selection_->current();
  if (not comparing_ or not selected) {
    return std::nullopt;
  }
  const auto place = set_->place_for(*selected);
  if (place) {
    return Candidate{.station = *selected, .slot = *place};
  }
  if (place.error() == AddRefused::full) {
    return Candidate{.station = *selected, .slot = std::nullopt};
  }
  return std::nullopt;
}

bool ComparePanel::hasCandidate() const { return candidate().has_value(); }

QString ComparePanel::candidateName() const {
  const auto offered = candidate();
  return offered ? facts_of(sources_, offered->station).name : QString{};
}

QString ComparePanel::candidateLetter() const {
  const auto offered = candidate();
  return offered and offered->slot ? letter_of(*offered->slot) : QString{};
}

void ComparePanel::addCandidate() {
  if (const auto offered = candidate()) {
    set_->add(offered->station);  // when full, the set tells that it refused
  }
}

}  // namespace mov::app
