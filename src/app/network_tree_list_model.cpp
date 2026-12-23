// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/network_tree_list_model.hpp"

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
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/view/country.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/network_rows.hpp"
#include "mov/view/network_tree.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString text(std::string_view s) {
  return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

[[nodiscard]] bool has_node(const std::vector<view::TreeRow>& rows,
                            std::size_t node) {
  return std::ranges::binary_search(rows, node, {}, &view::TreeRow::node);
}

/// The roles whose value differs between two rows of one node.
[[nodiscard]] QList<int> changed_roles(const view::TreeRow& was,
                                       const view::TreeRow& now,
                                       std::optional<std::uint32_t> count_was,
                                       std::optional<std::uint32_t> count_now) {
  QList<int> roles;
  if (was.expanded != now.expanded) {
    roles.push_back(NetworkTreeListModel::ExpandedRole);
  }
  using view::Coverage;
  if ((was.coverage == Coverage::all) != (now.coverage == Coverage::all)) {
    roles.push_back(NetworkTreeListModel::ShownRole);
  }
  if ((was.coverage == Coverage::some) != (now.coverage == Coverage::some)) {
    roles.push_back(NetworkTreeListModel::PartlyShownRole);
  }
  if (was.caption != now.caption) {
    roles.push_back(NetworkTreeListModel::CaptionRole);
  }
  if (was.matches != now.matches) {
    roles.push_back(NetworkTreeListModel::MatchesRole);
  }
  if (count_was != count_now) {
    roles.push_back(NetworkTreeListModel::InViewRole);
  }
  if (count_was.has_value() != count_now.has_value()) {
    roles.push_back(NetworkTreeListModel::CountKnownRole);
  }
  return roles;
}

}  // namespace

NetworkTreeListModel::NetworkTreeListModel(view::NetworkTree tree,
                                           view::ShownTypes shown,
                                           view::NetworkTree::Fold fold,
                                           EditShown on_edit, QObject* parent)
    : QAbstractListModel{parent},
      tree_{std::move(tree)},
      fold_{std::move(fold)},
      shown_{std::move(shown)},
      rows_{tree_.rows(shown_, saved_, folded_)},
      row_counts_(rows_.size()),
      on_edit_{std::move(on_edit)} {}

NetworkTreeListModel::~NetworkTreeListModel() = default;

const view::GroupStates& NetworkTreeListModel::groups() const noexcept {
  return working_ ? *working_ : saved_;
}

void NetworkTreeListModel::set_groups(view::GroupStates groups) {
  if (working_) {
    working_ = std::move(groups);
  } else {
    saved_ = std::move(groups);
    if (on_groups_) {
      on_groups_(saved_);
    }
  }
  rebuild();
}

void NetworkTreeListModel::update(view::ShownTypes shown, TreeCounts counts) {
  shown_ = std::move(shown);
  counts_ = std::move(counts);
  rebuild();
}

void NetworkTreeListModel::set_saved_groups(view::GroupStates groups) {
  if (groups == saved_) {
    return;
  }
  saved_ = std::move(groups);
  if (not working_) {
    rebuild();
  }
}

void NetworkTreeListModel::set_groups_editor(EditGroups on_edit) {
  on_groups_ = std::move(on_edit);
}

void NetworkTreeListModel::setFilter(const QString& text) {
  if (text == filter_) {
    return;
  }
  filter_ = text;
  const QString trimmed = text.trimmed();
  folded_ = trimmed.isEmpty() ? std::string{} : fold_(trimmed.toStdString());
  // Each new text starts from the user's groups: the working copy is
  // dropped, and with it any opening done under the old text.
  working_ = folded_.empty() ? std::nullopt
                             : std::optional{tree_.opened_for(folded_, saved_)};
  rebuild();
  // The marks follow the text, which rebuild() does not compare.
  if (not rows_.empty()) {
    Q_EMIT dataChanged(index(0), index(static_cast<int>(rows_.size()) - 1),
                       {MatchStartRole, MatchLengthRole});
  }
  Q_EMIT filterChanged();
}

QString NetworkTreeListModel::filterCaption() const {
  return text(tree_.filter_caption(folded_, filter_.trimmed().toStdString()));
}

bool NetworkTreeListModel::nothingMatches() const {
  return not folded_.empty() and rows_.empty();
}

int NetworkTreeListModel::networkCount() const {
  return static_cast<int>(tree_.networks().size());
}

std::optional<std::size_t> NetworkTreeListModel::node_at(int row) const {
  if (row < 0 or std::cmp_greater_equal(row, rows_.size())) {
    return std::nullopt;
  }
  return rows_[static_cast<std::size_t>(row)].node;
}

void NetworkTreeListModel::setShown(int row, bool on) {
  if (const auto node = node_at(row)) {
    on_edit_(tree_.with_node(shown_, *node, on));
  }
}

void NetworkTreeListModel::setExpanded(int row, bool open) {
  const auto node = node_at(row);
  if (not node or not tree_.group_key(*node)) {
    return;
  }
  set_groups(tree_.with_open(*node, open, groups()));
}

void NetworkTreeListModel::expandSiblings(int row) {
  if (const auto node = node_at(row)) {
    set_groups(tree_.siblings_opened(*node, groups()));
  }
}

void NetworkTreeListModel::collapseAll() {
  set_groups(tree_.all_closed(groups()));
}

std::optional<std::uint32_t> NetworkTreeListModel::in_view(
    std::size_t node) const {
  const auto at = [](const auto& counts, std::size_t i) {
    return i < counts.size() ? counts[i] : std::nullopt;
  };
  return std::visit(
      core::Overloaded{
          [&](const view::CountryNode&) {
            std::optional<std::uint32_t> sum;
            for (const std::size_t child : tree_.children(node)) {
              if (const auto n = in_view(child)) {
                sum = sum.value_or(0) + *n;
              }
            }
            return sum;
          },
          [&](view::NetworkNode n) {
            return at(counts_.by_network, n.network);
          },
          [&](view::TypeNode t) { return at(counts_.by_type, t.type); }},
      tree_.node(node));
}

void NetworkTreeListModel::rebuild() {
  const std::vector<view::TreeRow> next = tree_.rows(shown_, groups(), folded_);
  // Both lists are in node order, so the rows that stay are in the same
  // order in both: remove the rows that go (from the bottom, by runs),
  // then insert the rows that come (from the top, by runs).
  for (std::size_t end = rows_.size(); end > 0;) {
    if (has_node(next, rows_[end - 1].node)) {
      --end;
      continue;
    }
    std::size_t first = end - 1;
    while (first > 0 and not has_node(next, rows_[first - 1].node)) {
      --first;
    }
    beginRemoveRows({}, static_cast<int>(first), static_cast<int>(end - 1));
    rows_.erase(rows_.begin() + static_cast<std::ptrdiff_t>(first),
                rows_.begin() + static_cast<std::ptrdiff_t>(end));
    row_counts_.erase(row_counts_.begin() + static_cast<std::ptrdiff_t>(first),
                      row_counts_.begin() + static_cast<std::ptrdiff_t>(end));
    endRemoveRows();
    end = first;
  }
  // What stays is now a subsequence of next: each run of next's nodes
  // that rows_ lacks goes in before the row that follows it.
  std::vector<std::size_t> kept;
  std::ranges::transform(rows_, std::back_inserter(kept), &view::TreeRow::node);
  const auto is_kept = [&kept](std::size_t node) {
    return std::ranges::binary_search(kept, node);
  };
  for (std::size_t i = 0; i < next.size();) {
    if (is_kept(next[i].node)) {
      ++i;
      continue;
    }
    std::size_t end = i + 1;
    while (end < next.size() and not is_kept(next[end].node)) {
      ++end;
    }
    beginInsertRows({}, static_cast<int>(i), static_cast<int>(end - 1));
    std::vector<std::optional<std::uint32_t>> counts;
    for (std::size_t k = i; k < end; ++k) {
      counts.push_back(in_view(next[k].node));
    }
    rows_.insert(rows_.begin() + static_cast<std::ptrdiff_t>(i),
                 next.begin() + static_cast<std::ptrdiff_t>(i),
                 next.begin() + static_cast<std::ptrdiff_t>(end));
    row_counts_.insert(row_counts_.begin() + static_cast<std::ptrdiff_t>(i),
                       counts.begin(), counts.end());
    endInsertRows();
    i = end;
  }
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const std::optional<std::uint32_t> count = in_view(next[i].node);
    const QList<int> roles =
        changed_roles(rows_[i], next[i], row_counts_[i], count);
    rows_[i] = next[i];
    row_counts_[i] = count;
    if (not roles.isEmpty()) {
      const QModelIndex changed = index(static_cast<int>(i));
      Q_EMIT dataChanged(changed, changed, roles);
    }
  }
}

int NetworkTreeListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

QVariant NetworkTreeListModel::data(const QModelIndex& index, int role) const {
  if (not checkIndex(index, CheckIndexOption::IndexIsValid |
                                CheckIndexOption::ParentIsInvalid)) {
    return {};
  }
  const auto at = static_cast<std::size_t>(index.row());
  return role <= DepthRole ? node_data(rows_[at], role) : row_data(at, role);
}

QVariant NetworkTreeListModel::node_data(const view::TreeRow& row,
                                         int role) const {
  const view::TreeNode& node = tree_.node(row.node);
  switch (role) {
    case KindRole:
      return std::visit(
          core::Overloaded{
              [](const view::CountryNode&) {
                return QStringLiteral("country");
              },
              [](view::NetworkNode) { return QStringLiteral("network"); },
              [](view::TypeNode) { return QStringLiteral("type"); }},
          node);
    case ProviderRole:
      // A network's own, or its type's.
      return std::visit(
          core::Overloaded{[](const view::CountryNode&) { return QString{}; },
                           [this](view::NetworkNode n) {
                             return text(tree_.networks()[n.network].token);
                           },
                           [this](view::TypeNode t) {
                             return text(tree_.networks()[t.network].token);
                           }},
          node);
    case TypeRole: {
      const auto* const t = std::get_if<view::TypeNode>(&node);
      return t != nullptr ? text(tree_.type_of(*t).token) : QString{};
    }
    case BadgeRole: {
      const auto* const c = std::get_if<view::CountryNode>(&node);
      const auto* const code =
          c != nullptr ? std::get_if<view::CountryCode>(&c->country) : nullptr;
      return code != nullptr ? text(code->view()) : QString{};
    }
    case LabelRole:
      return text(tree_.name(row.node));
    case DepthRole:
      return static_cast<int>(row.depth);
    default:
      return {};
  }
}

QVariant NetworkTreeListModel::row_data(std::size_t at, int role) const {
  const view::TreeRow& row = rows_[at];
  switch (role) {
    case ExpandableRole:
      return row.expandable;
    case ExpandedRole:
      return row.expanded;
    case ShownRole:
      return row.coverage == view::Coverage::all;
    case PartlyShownRole:
      return row.coverage == view::Coverage::some;
    case CaptionRole:
      return text(row.caption);
    case InViewRole: {
      const auto count = row_counts_[at];
      // A count is at most the catalogs' size, far below INT_MAX.
      return count ? QVariant{static_cast<int>(*count)} : QVariant{};
    }
    case CountKnownRole:
      return row_counts_[at].has_value();
    case MatchesRole:
      return row.matches;
    case MatchStartRole:
      return static_cast<int>(std::max(match_start(row), qsizetype{0}));
    case MatchLengthRole:
      return match_start(row) < 0 ? 0
                                  : static_cast<int>(filter_.trimmed().size());
    default:
      return {};
  }
}

qsizetype NetworkTreeListModel::match_start(const view::TreeRow& row) const {
  const QString typed = filter_.trimmed();
  return row.matches and not typed.isEmpty()
             ? text(tree_.name(row.node)).indexOf(typed, 0, Qt::CaseInsensitive)
             : qsizetype{-1};
}

QHash<int, QByteArray> NetworkTreeListModel::roleNames() const {
  return {{KindRole, "kind"},
          {ProviderRole, "provider"},
          {TypeRole, "type"},
          {BadgeRole, "badge"},
          {LabelRole, "label"},
          {DepthRole, "depth"},
          {ExpandableRole, "expandable"},
          {ExpandedRole, "expanded"},
          {ShownRole, "shown"},
          {PartlyShownRole, "partlyShown"},
          {CaptionRole, "caption"},
          {InViewRole, "inView"},
          {CountKnownRole, "countKnown"},
          {MatchesRole, "matches"},
          {MatchStartRole, "matchStart"},
          {MatchLengthRole, "matchLength"}};
}

}  // namespace mov::app
