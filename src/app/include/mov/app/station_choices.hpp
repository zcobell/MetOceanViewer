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
#include <QtCore/Qt>
#include <optional>
#include <vector>

#include "mov/app/station_facts.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class CompareSet;
class Selection;

/// One of a few stations to choose from.
struct StationChoice {
  view::StationRef ref;
  StationFacts facts;
  /// Its station types' labels, in one text (types_text).
  QString types;
  /// Its letter in the compare set, if it is a member.
  std::optional<view::CompareSlot> slot;
  bool selected;
  friend bool operator==(const StationChoice&, const StationChoice&) = default;
};

/// A few stations to choose one of (decision 154): those that lie on each other
/// on the map (StationsHere). Which of them is selected and which are compared
/// follows the selection and the compare set. The roles, by QML's names:
/// `name`, `source` and `layerColor` (Tokens.sourceStyle), `network` (its
/// source's name), `detail` (the second line), `selected`, `mark` (a ChartColor
/// with the letter of a compared one; without a letter otherwise), and
/// `spokenName` and `spokenDetail` for screen readers. Registered for QML by ui
/// as the uncreatable type `StationChoices`. GUI thread. Not final: QML's
/// registration derives from it.
class StationChoices : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(int count READ count NOTIFY rowsChanged FINAL)
  /// The selected station's row; -1 when it is not one of them.
  Q_PROPERTY(int selectedRow READ selectedRow NOTIFY marksChanged FINAL)

 public:
  enum Role : int {
    NameRole = Qt::UserRole + 1,
    SourceRole,
    LayerColorRole,
    NetworkRole,
    DetailRole,
    SelectedRole,
    MarkRole,
    SpokenNameRole,
    SpokenDetailRole,
  };

  /// Each reference must outlive the object.
  StationChoices(StationSources sources, const Selection& selection,
                 const CompareSet& compared, QObject* parent = nullptr);
  StationChoices(const StationChoices&) = delete;
  StationChoices& operator=(const StationChoices&) = delete;
  StationChoices(StationChoices&&) = delete;
  StationChoices& operator=(StationChoices&&) = delete;
  ~StationChoices() override;

  /// Shows `stations`, in that order.
  void show(const std::vector<view::StationRef>& stations);

  [[nodiscard]] const std::vector<StationChoice>& rows() const noexcept {
    return rows_;
  }
  [[nodiscard]] bool contains(const view::StationRef& station) const;
  /// The station of `row`; nullopt for no row.
  [[nodiscard]] std::optional<view::StationRef> station_at(int row) const;
  [[nodiscard]] int count() const noexcept {
    return static_cast<int>(rows_.size());
  }
  [[nodiscard]] int selectedRow() const;

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 Q_SIGNALS:
  void rowsChanged();
  /// What is selected or compared changed, or the rows did.
  void marksChanged();

 private:
  void update_marks();

  StationSources sources_;
  const Selection& selection_;
  const CompareSet& set_;
  std::vector<StationChoice> rows_;
};

}  // namespace mov::app
