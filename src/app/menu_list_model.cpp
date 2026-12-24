// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/menu_list_model.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QtCore/QtTypes>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/app/search_fold.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/word_match.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString text_of(std::string_view s) {
  return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

/// What the filter searches in a row, folded.
[[nodiscard]] std::string searched(const view::MenuRow& row) {
  return fold_for_search(text_of(row.label) + QLatin1Char{' '} +
                         text_of(row.detail) + QLatin1Char{' '} +
                         text_of(row.group));
}

}  // namespace

MenuListModel::MenuListModel(QObject* parent) : QAbstractListModel{parent} {}

MenuListModel::~MenuListModel() = default;

void MenuListModel::set_menu(view::Menu menu) {
  if (menu == menu_) {
    return;
  }
  if (menu.rows == menu_.rows) {
    // The chosen row only: the list keeps its rows and place.
    const auto old = menu_.chosen;
    menu_.chosen = menu.chosen;
    for (const auto changed : {old, menu_.chosen}) {
      if (not changed) {
        continue;
      }
      const auto at = std::ranges::find(shown_, *changed);
      if (at != shown_.end()) {
        const QModelIndex i =
            index(static_cast<int>(std::distance(shown_.begin(), at)));
        Q_EMIT dataChanged(i, i, {ChosenRole});
      }
    }
    Q_EMIT rowsChanged();
    // A dormant row shows only while it is the chosen one.
    if (kept_rows() != shown_) {
      refilter();
      return;
    }
    Q_EMIT shownChanged();  // chosenIndex
    return;
  }
  menu_ = std::move(menu);
  folded_ = core::to_vector(menu_.rows | std::views::transform(searched));
  const bool had_filter = not filter_.isEmpty();
  filter_.clear();
  folded_filter_.clear();
  show_dormant_ = false;
  refilter();
  if (had_filter) {
    Q_EMIT filterChanged();
  }
  Q_EMIT rowsChanged();
}

void MenuListModel::setFilter(const QString& filter) {
  if (filter == filter_) {
    return;
  }
  filter_ = filter;
  folded_filter_ = fold_for_search(filter);
  refilter();
  Q_EMIT filterChanged();
}

void MenuListModel::setShowDormant(bool show) {
  if (show == show_dormant_) {
    return;
  }
  show_dormant_ = show;
  refilter();
}

bool MenuListModel::filtering() const {
  return folded_filter_.find_first_not_of(' ') != std::string::npos;
}

bool MenuListModel::tucked_away(std::size_t row) const {
  return menu_.rows[row].dormant and menu_.chosen != row;
}

bool MenuListModel::keeps(std::size_t row) const {
  if (filtering()) {
    return view::matches_words(folded_[row], folded_filter_);
  }
  return show_dormant_ or not tucked_away(row);
}

std::vector<std::size_t> MenuListModel::kept_rows() const {
  return core::to_vector(
      std::views::iota(std::size_t{0}, menu_.rows.size()) |
      std::views::filter([this](std::size_t row) { return keeps(row); }));
}

void MenuListModel::refilter() {
  beginResetModel();
  shown_ = kept_rows();
  endResetModel();
  Q_EMIT shownChanged();
}

int MenuListModel::count() const noexcept {
  return static_cast<int>(shown_.size());
}

int MenuListModel::total() const noexcept {
  return static_cast<int>(menu_.rows.size());
}

int MenuListModel::hiddenCount() const noexcept {
  return filtering() ? 0 : total() - count();
}

QString MenuListModel::hiddenGroup() const {
  if (hiddenCount() == 0) {
    return {};
  }
  const auto rows = std::views::iota(std::size_t{0}, menu_.rows.size());
  const auto hidden = std::ranges::find_if(
      rows, [this](std::size_t row) { return tucked_away(row); });
  return hidden == rows.end() ? QString{} : text_of(menu_.rows[*hidden].group);
}

int MenuListModel::chosenIndex() const {
  if (not menu_.chosen) {
    return -1;
  }
  const auto at = std::ranges::find(shown_, *menu_.chosen);
  return at == shown_.end()
             ? -1
             : static_cast<int>(std::distance(shown_.begin(), at));
}

QString MenuListModel::chosenLabel() const {
  return menu_.chosen ? text_of(menu_.rows[*menu_.chosen].label) : QString{};
}

QString MenuListModel::chosenDetail() const {
  return menu_.chosen ? text_of(menu_.rows[*menu_.chosen].detail) : QString{};
}

int MenuListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : count();
}

QVariant MenuListModel::data(const QModelIndex& index, int role) const {
  if (not checkIndex(index, CheckIndexOption::IndexIsValid |
                                CheckIndexOption::ParentIsInvalid)) {
    return {};
  }
  const std::size_t row = shown_[static_cast<std::size_t>(index.row())];
  const view::MenuRow& item = menu_.rows[row];
  switch (role) {
    case Qt::DisplayRole:
    case LabelRole:
      return text_of(item.label);
    case DetailRole:
      return text_of(item.detail);
    case GroupRole:
      return text_of(item.group);
    case ChosenRole:
      return menu_.chosen == row;
    case RowRole:
      return static_cast<int>(row);
    case DormantRole:
      return item.dormant;
    default:
      return {};
  }
}

QHash<int, QByteArray> MenuListModel::roleNames() const {
  return {{LabelRole, "label"}, {DetailRole, "detail"},
          {GroupRole, "group"}, {ChosenRole, "chosen"},
          {RowRole, "row"},     {DormantRole, "dormant"}};
}

}  // namespace mov::app
