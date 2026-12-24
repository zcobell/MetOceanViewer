// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <cstddef>
#include <string>
#include <vector>

#include "mov/view/menu_rows.hpp"

namespace mov::app {

/// One menu of the Details bar (docs/gui-design.md §4.7) as a list QML
/// shows in groups: the rows of a view::Menu that the typed filter keeps,
/// each with its label, detail, group (the list's section) and whether it
/// is the chosen row. `row` is a shown row's place in the whole menu: what
/// Query's choose functions take.
///
/// The filter matches every word typed anywhere in a row's label, detail
/// and group, folded as search folds (fold_for_search). Dormant rows (a
/// USGS series with no recent data) are hidden while the filter is empty,
/// until showDormant, except the chosen one; hiddenCount says how many and
/// hiddenGroup what they are. Query owns two, the
/// product and datum menus, and sets their rows. GUI thread. Registered for
/// QML by ui as the uncreatable type `MenuListModel`. Not final: QML's
/// registration derives from it.
class MenuListModel : public QAbstractListModel {
  Q_OBJECT
  /// What the user typed in the menu's filter field.
  Q_PROPERTY(
      QString filter READ filter WRITE setFilter NOTIFY filterChanged FINAL)
  /// Shows the dormant rows while the filter is empty.
  Q_PROPERTY(bool showDormant READ showDormant WRITE setShowDormant NOTIFY
                 shownChanged FINAL)
  /// The rows shown.
  Q_PROPERTY(int count READ count NOTIFY shownChanged FINAL)
  /// Every row of the menu, shown or not.
  Q_PROPERTY(int total READ total NOTIFY rowsChanged FINAL)
  /// The dormant rows hidden (0 while the filter has text).
  Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY shownChanged FINAL)
  /// The hidden rows' group ("No data in 30 days"); empty when none is
  /// hidden.
  Q_PROPERTY(QString hiddenGroup READ hiddenGroup NOTIFY shownChanged FINAL)
  /// The chosen row's place among the shown rows; -1 when none is chosen
  /// or the filter hides it.
  Q_PROPERTY(int chosenIndex READ chosenIndex NOTIFY shownChanged FINAL)
  /// The chosen row's label and detail; empty when none is chosen.
  Q_PROPERTY(QString chosenLabel READ chosenLabel NOTIFY rowsChanged FINAL)
  Q_PROPERTY(QString chosenDetail READ chosenDetail NOTIFY rowsChanged FINAL)

 public:
  enum Role : int {
    LabelRole = Qt::UserRole + 1,
    DetailRole,
    GroupRole,
    /// Whether it is the chosen row.
    ChosenRole,
    /// Its place in the whole menu (QML's role name `row`).
    RowRole,
    DormantRole,
  };

  explicit MenuListModel(QObject* parent = nullptr);
  MenuListModel(const MenuListModel&) = delete;
  MenuListModel& operator=(const MenuListModel&) = delete;
  MenuListModel(MenuListModel&&) = delete;
  MenuListModel& operator=(MenuListModel&&) = delete;
  ~MenuListModel() override;

  /// Shows `menu`. Rows equal to the current ones only move the chosen
  /// mark (no reset, so an open list keeps its place, unless the mark
  /// leaves or takes a dormant row); others reset the list and clear the
  /// filter and showDormant.
  void set_menu(view::Menu menu);

  [[nodiscard]] const view::Menu& menu() const noexcept { return menu_; }

  [[nodiscard]] QString filter() const { return filter_; }
  void setFilter(const QString& filter);
  [[nodiscard]] bool showDormant() const noexcept { return show_dormant_; }
  void setShowDormant(bool show);
  [[nodiscard]] int count() const noexcept;
  [[nodiscard]] int total() const noexcept;
  [[nodiscard]] int hiddenCount() const noexcept;
  [[nodiscard]] QString hiddenGroup() const;
  [[nodiscard]] int chosenIndex() const;
  [[nodiscard]] QString chosenLabel() const;
  [[nodiscard]] QString chosenDetail() const;

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 Q_SIGNALS:
  void filterChanged();
  /// The rows shown changed (the filter, showDormant, or the menu).
  void shownChanged();
  /// The menu's rows or its chosen row changed.
  void rowsChanged();

 private:
  /// Recomputes the shown rows, resetting the list.
  void refilter();
  /// Whether the filter has a word.
  [[nodiscard]] bool filtering() const;
  /// Whether `row` waits behind showDormant when nothing filters: dormant,
  /// and not the chosen row.
  [[nodiscard]] bool tucked_away(std::size_t row) const;
  [[nodiscard]] bool keeps(std::size_t row) const;
  /// The rows to show, in order.
  [[nodiscard]] std::vector<std::size_t> kept_rows() const;

  view::Menu menu_;
  /// Each row's label, detail and group, folded, for the filter.
  std::vector<std::string> folded_;
  QString filter_;
  std::string folded_filter_;
  bool show_dormant_ = false;
  /// The rows shown, as places in menu_.rows.
  std::vector<std::size_t> shown_;
};

}  // namespace mov::app
