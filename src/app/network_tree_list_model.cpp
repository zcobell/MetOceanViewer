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
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/list_row.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/in_view.hpp"
#include "mov/view/last_shown.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/network_tree.hpp"

namespace mov::app {

namespace {

[[nodiscard]] NetworkTreeListModel::Coverage to_model(view::Coverage coverage) {
  using enum NetworkTreeListModel::Coverage;
  switch (coverage) {
    case view::Coverage::none:
      return Hidden;
    case view::Coverage::some:
      return PartlyShown;
    case view::Coverage::all:
      return Shown;
  }
  std::unreachable();  // the switch is total
}

/// Whether `rows` (in node order) has `node`'s row.
template <class Row>
[[nodiscard]] bool has_node(const std::vector<Row>& rows,
                            view::NodeIndex node) {
  return std::ranges::binary_search(rows, node, {},
                                    [](const Row& r) { return r.row.node; });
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
  if (was.coverage != now.coverage) {
    roles.push_back(NetworkTreeListModel::CoverageRole);
  }
  if (was.caption != now.caption) {
    roles.push_back(NetworkTreeListModel::CaptionRole);
  }
  if (was.spoken != now.spoken) {
    roles.push_back(NetworkTreeListModel::SpokenRole);
  }
  if (count_was != count_now) {
    roles.push_back(NetworkTreeListModel::InViewRole);
  }
  if (count_was.has_value() != count_now.has_value()) {
    roles.push_back(NetworkTreeListModel::CountKnownRole);
  }
  return roles;
}

/// `ranges` of `text` in UTF-16 units, as MarksRole has them.
[[nodiscard]] QList<int> in_utf16(const std::vector<view::NameRange>& ranges,
                                  std::string_view text) {
  QList<int> out;
  for (const view::NameRange range : ranges) {
    out.push_back(
        static_cast<int>(to_qstring(text.substr(0, range.start)).size()));
    out.push_back(static_cast<int>(
        to_qstring(text.substr(range.start, range.length)).size()));
  }
  return out;
}

}  // namespace

NetworkTreeListModel::NetworkTreeListModel(view::NetworkTree tree,
                                           view::ShownTypes shown,
                                           view::ShownTypes defaults,
                                           EditShown on_edit, QObject* parent)
    : QAbstractListModel{parent},
      tree_{std::move(tree)},
      shown_{std::move(shown)},
      last_shown_{std::move(defaults)},
      rows_{rows_now()},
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
  last_shown_.follow(tree_, shown_, shown);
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
  tree_filter_ = tree_.filter(text.toStdString());
  // Each new text starts from the user's groups: the working copy is
  // dropped, and with it any opening done under the old text.
  working_ = tree_filter_.empty()
                 ? std::nullopt
                 : std::optional{tree_.opened_for(tree_filter_, saved_)};
  rebuild();
  // The marks follow the text, which rebuild() does not compare.
  if (not rows_.empty()) {
    Q_EMIT dataChanged(index(0), index(static_cast<int>(rows_.size()) - 1),
                       {MarksRole, CountryMarksRole});
  }
  Q_EMIT filterChanged();
}

QString NetworkTreeListModel::filterCaption() const {
  return to_qstring(tree_.filter_caption(tree_filter_));
}

bool NetworkTreeListModel::nothingMatches() const {
  return filtering() and rows_.empty();
}

int NetworkTreeListModel::networkCount() const {
  return static_cast<int>(tree_.networks().size());
}

std::optional<view::NodeIndex> NetworkTreeListModel::node_at(int row) const {
  if (row < 0 or std::cmp_greater_equal(row, rows_.size())) {
    return std::nullopt;
  }
  return rows_[static_cast<std::size_t>(row)].row.node;
}

void NetworkTreeListModel::clickEye(int row) {
  if (const auto node = node_at(row)) {
    on_edit_(last_shown_.clicked(tree_, *node, shown_));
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

int NetworkTreeListModel::parentRow(int row) const {
  const auto up = node_at(row).and_then(
      [this](view::NodeIndex node) { return tree_.parent(node); });
  if (not up) {
    return -1;
  }
  // A listed row's parent is listed, above it.
  const auto found = std::ranges::lower_bound(
      rows_, *up, {}, [](const Row& r) { return r.row.node; });
  return static_cast<int>(found - rows_.begin());
}

int NetworkTreeListModel::firstMatch() const {
  const auto found =
      std::ranges::find_if(rows_, [](const Row& r) { return r.row.matches; });
  return found == rows_.end() ? -1 : static_cast<int>(found - rows_.begin());
}

std::vector<NetworkTreeListModel::Row> NetworkTreeListModel::rows_now() const {
  std::vector<view::TreeRow> shown = tree_.rows(shown_, groups(), tree_filter_);
  std::vector<Row> rows;
  rows.reserve(shown.size());
  // A loop: it moves out of each, which a transform view must not.
  for (view::TreeRow& row : shown) {
    const auto count = in_view(row.node);
    rows.push_back(Row{.row = std::move(row), .count = count});
  }
  return rows;
}

std::optional<std::uint32_t> NetworkTreeListModel::in_view(
    view::NodeIndex node) const {
  const auto at = [](const auto& counts, std::size_t i) {
    return i < counts.size() ? counts[i] : std::nullopt;
  };
  return std::visit(
      core::Overloaded{
          [&](view::RegionNode) {
            return view::sum_of_known(
                tree_.children(node) |
                std::views::transform(
                    [this](view::NodeIndex child) { return in_view(child); }));
          },
          [&](view::NetworkNode n) {
            return at(counts_.by_network, view::to_index(n.network));
          },
          [&](view::TypeNode t) {
            return at(counts_.by_type, view::to_index(t.type));
          }},
      tree_.node(node));
}

void NetworkTreeListModel::rebuild() {
  const std::vector<Row> next = rows_now();
  const auto place = [](std::size_t i) {
    return static_cast<std::ptrdiff_t>(i);
  };
  // Both lists are in node order, so the rows that stay are in the same
  // order in both: remove the rows that go (from the bottom, by runs),
  // then insert the rows that come (from the top, by runs).
  for (std::size_t end = rows_.size(); end > 0;) {
    if (has_node(next, rows_[end - 1].row.node)) {
      --end;
      continue;
    }
    std::size_t first = end - 1;
    while (first > 0 and not has_node(next, rows_[first - 1].row.node)) {
      --first;
    }
    beginRemoveRows({}, static_cast<int>(first), static_cast<int>(end - 1));
    rows_.erase(rows_.begin() + place(first), rows_.begin() + place(end));
    endRemoveRows();
    end = first;
  }
  // rows_ is now a subsequence of next: at each place i where the two
  // differ, the run of next's nodes that rows_ lacks goes in.
  for (std::size_t i = 0; i < next.size();) {
    std::size_t end = i;
    while (end < next.size() and not has_node(rows_, next[end].row.node)) {
      ++end;
    }
    if (end == i) {
      ++i;
      continue;
    }
    beginInsertRows({}, static_cast<int>(i), static_cast<int>(end - 1));
    rows_.insert(rows_.begin() + place(i), next.begin() + place(i),
                 next.begin() + place(end));
    endInsertRows();
    i = end;
  }
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const QList<int> roles =
        changed_roles(rows_[i].row, next[i].row, rows_[i].count, next[i].count);
    rows_[i] = next[i];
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
  if (not is_row_of(*this, index)) {
    return {};
  }
  const Row& row = rows_[static_cast<std::size_t>(index.row())];
  return role <= DepthRole ? node_data(row.row, role) : row_data(row, role);
}

QVariant NetworkTreeListModel::node_data(const view::TreeRow& row,
                                         int role) const {
  const view::TreeNode& node = tree_.node(row.node);
  switch (role) {
    case KindRole:
      return QVariant::fromValue(std::visit(
          core::Overloaded{[](view::RegionNode) { return RowKind::Region; },
                           [](view::NetworkNode) { return RowKind::Network; },
                           [](view::TypeNode) { return RowKind::Type; }},
          node));
    case ProviderRole:
      // A network's own, or its type's.
      return std::visit(
          core::Overloaded{[](view::RegionNode) { return QString{}; },
                           [this](view::NetworkNode n) {
                             return to_qstring(tree_.network(n.network).token);
                           },
                           [this](view::TypeNode t) {
                             return to_qstring(tree_.network(t.network).token);
                           }},
          node);
    case TypeRole: {
      const auto* const t = std::get_if<view::TypeNode>(&node);
      return t != nullptr ? to_qstring(tree_.type_of(*t).token) : QString{};
    }
    case CountryRole:
      return to_qstring(tree_.named_country(row.node));
    case LabelRole:
      return to_qstring(tree_.name(row.node));
    case DepthRole:
      return static_cast<int>(row.depth);
    default:
      return {};
  }
}

QVariant NetworkTreeListModel::row_data(const Row& at, int role) const {
  const view::TreeRow& row = at.row;
  switch (role) {
    case ExpandableRole:
      return row.expandable;
    case ExpandedRole:
      return row.expanded;
    case CoverageRole:
      return QVariant::fromValue(to_model(row.coverage));
    case CaptionRole:
      return to_qstring(row.caption);
    case SpokenRole:
      return to_qstring(row.spoken);
    case InViewRole: {
      // A count is at most the catalogs' size, far below INT_MAX.
      return at.count ? QVariant{static_cast<int>(*at.count)} : QVariant{};
    }
    case CountKnownRole:
      return at.count.has_value();
    case MarksRole:
      return QVariant::fromValue(
          in_utf16(tree_.marks(row.node, tree_filter_), tree_.name(row.node)));
    case CountryMarksRole:
      return QVariant::fromValue(
          in_utf16(tree_.country_marks(row.node, tree_filter_),
                   tree_.named_country(row.node)));
    default:
      return {};
  }
}

QHash<int, QByteArray> NetworkTreeListModel::roleNames() const {
  return {{KindRole, "kind"},
          {ProviderRole, "provider"},
          {TypeRole, "type"},
          {CountryRole, "country"},
          {LabelRole, "label"},
          {DepthRole, "depth"},
          {ExpandableRole, "expandable"},
          {ExpandedRole, "expanded"},
          {CoverageRole, "coverage"},
          {CaptionRole, "caption"},
          {SpokenRole, "spoken"},
          {InViewRole, "inView"},
          {CountKnownRole, "countKnown"},
          {MarksRole, "marks"},
          {CountryMarksRole, "countryMarks"}};
}

}  // namespace mov::app
