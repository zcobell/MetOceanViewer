// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QtCore/QtGlobal>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "mov/view/group_states.hpp"
#include "mov/view/last_shown.hpp"
#include "mov/view/network_tree.hpp"

namespace mov::app {

/// Stations in view, as the Data panel counts them; nullopt while not known
/// (no layer installed, or no view settled yet).
struct TreeCounts {
  /// By view::TypeNumber: the type's stations in view,
  /// shown or not.
  std::vector<std::optional<std::uint32_t>> by_type;
  /// By view::NetworkPlace: the stations it draws,
  /// each once.
  std::vector<std::optional<std::uint32_t>> by_network;
  friend bool operator==(const TreeCounts&, const TreeCounts&) = default;
};

/// The Data panel's "Observation networks" (docs/gui-design.md §6.6, decision
/// 113): the rows of a view::NetworkTree that show, region › network ›
/// type, each with its eye or switch, its caption and its count in view.
/// It holds the user's open groups, the filter and what the open state
/// was before the filter; the shown types and the counts are its owner's
/// (StationLayers), pushed with update(). A switch the user flips goes to
/// the owner as the new shown types; an open state the user changes goes
/// to the groups editor (the settings, `state/networkGroups`).
///
/// - The rows are the tree's rows() for the effective groups: while a
///   filter is typed, the user's groups with the matches' ancestors open
///   (NetworkTree::opened_for), changed by the user's own opening and
///   closing until the filter changes or clears, when the user's groups
///   come back untouched.
/// - A change inserts and removes only the rows that come or go (the rows
///   are in node order, so the two lists merge), and emits dataChanged with
///   the roles that changed on the rows that stay: a delegate, and the
///   keyboard's current row, survive opening and closing.
///
/// Registered for QML by ui as the uncreatable type
/// `NetworkTreeListModel`. GUI thread. Not final: QML's registration
/// derives from it.
class NetworkTreeListModel : public QAbstractListModel {
  Q_OBJECT
  /// The filter as the user types it; set by the filter field.
  Q_PROPERTY(
      QString filter READ filter WRITE setFilter NOTIFY filterChanged FINAL)
  /// The line under the filter field: "8 types match in 7 networks", or
  /// that nothing does; empty with no filter.
  Q_PROPERTY(
      QString filterCaption READ filterCaption NOTIFY filterChanged FINAL)
  /// A filter is typed: one with a word in it, not only spaces.
  Q_PROPERTY(bool filtering READ filtering NOTIFY filterChanged FINAL)
  /// A filter is typed and nothing matches it.
  Q_PROPERTY(bool nothingMatches READ nothingMatches NOTIFY filterChanged FINAL)
  /// How many networks the tree holds ("3 networks" by the heading).
  Q_PROPERTY(int networkCount READ networkCount CONSTANT FINAL)
  /// The regions are a level of the tree (two regions or more).
  Q_PROPERTY(bool regionLevel READ regionLevel CONSTANT FINAL)

 public:
  /// What a row is.
  enum class RowKind : quint8 { Region, Network, Type };
  Q_ENUM(RowKind)
  /// How much of the types under a row is shown (view::Coverage): its eye or
  /// switch.
  enum class Coverage : quint8 { Hidden, PartlyShown, Shown };
  Q_ENUM(Coverage)

  enum Role : int {
    /// The row's RowKind.
    KindRole = Qt::UserRole + 1,
    /// The network's provider token: its color and glyph
    /// (Tokens.sourceStyles); empty on a region row.
    ProviderRole,
    /// The type's token; empty on a region or network row.
    TypeRole,
    /// The country a network row names ("Norway"); empty where there is
    /// no need to, and on the other rows (view::NetworkTree::named_country).
    CountryRole,
    /// The row's name.
    LabelRole,
    /// How far the row is indented: 0 on the top level, and one more than
    /// its parent's below it. The last of the roles that never change
    /// (node_data).
    DepthRole,
    /// A region or network row, which opens and closes.
    ExpandableRole,
    /// An open region or network row.
    ExpandedRole,
    /// The row's Coverage.
    CoverageRole,
    /// The words under the name ("4 networks · 3 on", "Fixed stations
    /// off"); empty for none.
    CaptionRole,
    /// What a screen reader hears of the coverage and the caption
    /// (view::TreeRow::spoken).
    SpokenRole,
    /// Stations in view: of a type, shown or not; of a network, the
    /// stations drawn (each once); of a region, its networks' sum.
    /// Undefined in QML while not known.
    InViewRole,
    /// Whether InViewRole is known.
    CountKnownRole,
    /// Where the filter's words are in the name (NetworkTree::marks), as
    /// start, length, start, length... in UTF-16 units: a QList<int>, empty
    /// for none.
    MarksRole,
    /// The same in CountryRole's text.
    CountryMarksRole,
  };

  /// What the user's switch asks: the shown types after the flip.
  using EditShown = std::function<void(view::ShownTypes)>;
  /// What the user's opening or closing asks: the groups to remember.
  using EditGroups = std::function<void(view::GroupStates)>;

  /// `tree` with `shown` and no counts; the groups at their defaults until
  /// set_saved_groups. `defaults` are the types on by default, in every region
  /// (view::LastShown).
  NetworkTreeListModel(view::NetworkTree tree, view::ShownTypes shown,
                       view::ShownTypes defaults, EditShown on_edit,
                       QObject* parent = nullptr);
  NetworkTreeListModel(const NetworkTreeListModel&) = delete;
  NetworkTreeListModel& operator=(const NetworkTreeListModel&) = delete;
  NetworkTreeListModel(NetworkTreeListModel&&) = delete;
  NetworkTreeListModel& operator=(NetworkTreeListModel&&) = delete;
  ~NetworkTreeListModel() override;

  [[nodiscard]] const view::NetworkTree& tree() const noexcept { return tree_; }

  /// The shown types and the counts now.
  void update(view::ShownTypes shown, TreeCounts counts);
  /// The groups the user opened and closed, as remembered (at startup and
  /// on every settings change). While a filter is typed they show only
  /// once it clears.
  void set_saved_groups(view::GroupStates groups);
  /// Where the user's opening and closing goes, when no filter is typed.
  void set_groups_editor(EditGroups on_edit);
  [[nodiscard]] const view::GroupStates& saved_groups() const noexcept {
    return saved_;
  }

  [[nodiscard]] QString filter() const { return filter_; }
  /// Filters by `text` (NetworkTree::filter). Typing opens the matches'
  /// groups over the user's (the open state from before is kept); an empty
  /// text brings that open state back.
  void setFilter(const QString& text);
  [[nodiscard]] QString filterCaption() const;
  [[nodiscard]] bool filtering() const noexcept {
    return not tree_filter_.empty();
  }
  [[nodiscard]] bool nothingMatches() const;
  [[nodiscard]] int networkCount() const;
  [[nodiscard]] bool regionLevel() const noexcept {
    return tree_.has_region_level();
  }

  /// The user clicked the eye or switch of `row`: passes the shown types that
  /// makes (view::LastShown::clicked) to the editor. An index that is not a
  /// row is ignored, as in every call below.
  Q_INVOKABLE void clickEye(int row);
  /// Opens or closes the group at `row`; a type row is ignored.
  Q_INVOKABLE void setExpanded(int row, bool open);
  /// Opens `row`'s group and every group beside it (the `*` key).
  Q_INVOKABLE void expandSiblings(int row);
  /// Closes every group (Collapse all).
  Q_INVOKABLE void collapseAll();
  /// The row of `row`'s parent, or -1 for a row of the top level: where ←
  /// goes.
  [[nodiscard]] Q_INVOKABLE int parentRow(int row) const;
  /// The first row the filter matches, or -1 for none: where ↓ goes from
  /// the filter field.
  [[nodiscard]] Q_INVOKABLE int firstMatch() const;

  // No default arguments on overrides: a call through the model's own
  // type names them; one through QAbstractItemModel gets Qt's.
  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 Q_SIGNALS:
  void filterChanged();

 private:
  /// A row, with its count in view beside it.
  struct Row {
    view::TreeRow row;
    std::optional<std::uint32_t> count;
  };

  /// The rows for the state now.
  [[nodiscard]] std::vector<Row> rows_now() const;
  /// The groups the rows follow: the filter's working copy while one is
  /// typed, else the user's.
  [[nodiscard]] const view::GroupStates& groups() const noexcept;
  /// Sets the groups the rows follow: the working copy while a filter is
  /// typed, else the user's, which go to the editor.
  void set_groups(view::GroupStates groups);
  /// The node at `row`, or nullopt for an index that is not a row.
  [[nodiscard]] std::optional<view::NodeIndex> node_at(int row) const;
  [[nodiscard]] std::optional<std::uint32_t> in_view(
      view::NodeIndex node) const;
  /// Recomputes the rows: removes, inserts and updates.
  void rebuild();
  /// data() for the roles up to DepthRole: what the row's node is.
  [[nodiscard]] QVariant node_data(const view::TreeRow& row, int role) const;
  /// data() for the other roles: the row's state now.
  [[nodiscard]] QVariant row_data(const Row& at, int role) const;
  view::NetworkTree tree_;
  view::ShownTypes shown_;
  view::LastShown last_shown_;
  TreeCounts counts_;
  view::GroupStates saved_;
  /// While a filter is typed: the groups the rows follow.
  std::optional<view::GroupStates> working_;
  QString filter_;
  /// filter_, as the tree matches it.
  view::TreeFilter tree_filter_;
  std::vector<Row> rows_;
  EditShown on_edit_;
  EditGroups on_groups_;
};

}  // namespace mov::app
