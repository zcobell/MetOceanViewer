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
#include <variant>
#include <vector>

#include "mov/app/hwm_legend.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/geo.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class CompareSet;
class Selection;

/// One of a few stations and high-water marks to choose from.
struct StationChoice {
  view::Selected what;
  std::optional<core::Location> at{};
  QString name{};
  /// A station's source and layer's color (Tokens.sourceStyle); empty for a
  /// mark.
  QString source{};
  LayerColor layer_color{};
  /// A mark's class; dry for a station.
  HwmClass hwm_class{};
  QString detail{};
  /// For screen readers; the second without the letter.
  QString spoken_name{};
  QString spoken_detail{};
  /// Its letter in the compare set, if it is a member.
  std::optional<view::CompareSlot> slot{};
  bool selected = false;
  friend bool operator==(const StationChoice&, const StationChoice&) = default;
  [[nodiscard]] bool is_mark() const noexcept {
    return std::holds_alternative<view::HwmRef>(what);
  }
};

/// A few stations and high-water marks to choose one of: those that lie on each
/// other on the map (StationsHere). Which of them is selected and which are
/// compared follows the selection and the compare set. The roles, by QML's
/// names: `name`, `source` and `layerColor` (Tokens.sourceStyle), `isMark` and
/// `hwmClass`, `detail` (the second line), `selected`, `mark` (a ChartColor
/// with the letter of a compared one; without a letter otherwise), and
/// `spokenName` and `spokenDetail` for screen readers. Registered for QML by ui
/// as the uncreatable type `StationChoices`. GUI thread. Not final: QML's
/// registration derives from it.
class StationChoices : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(int count READ count NOTIFY rowsChanged FINAL)
  /// Whether any of them can be compared: a station, not a mark.
  Q_PROPERTY(bool anyStation READ anyStation NOTIFY rowsChanged FINAL)
  /// The selected one's row; -1 when it is not one of them.
  Q_PROPERTY(int selectedRow READ selectedRow NOTIFY marksChanged FINAL)

 public:
  enum Role : int {
    NameRole = Qt::UserRole + 1,
    SourceRole,
    LayerColorRole,
    IsMarkRole,
    HwmClassRole,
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

  /// Shows `these`, in that order.
  void show(const std::vector<view::Selected>& these);

  [[nodiscard]] const std::vector<StationChoice>& rows() const noexcept {
    return rows_;
  }
  [[nodiscard]] bool contains(const view::Selected& what) const;
  /// What `row` is of; nullopt for no row.
  [[nodiscard]] std::optional<view::Selected> at(int row) const;
  /// The station of `row`; nullopt for a mark's row, too.
  [[nodiscard]] std::optional<view::StationRef> station_at(int row) const;
  [[nodiscard]] int count() const noexcept {
    return static_cast<int>(rows_.size());
  }
  [[nodiscard]] bool anyStation() const;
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
  [[nodiscard]] StationChoice choice_of(const view::Selected& what) const;
  /// Gives `choice` its letter, and whether it is selected, as they are now.
  void follow_choice(StationChoice& choice) const;
  void update_marks();

  StationSources sources_;
  const Selection& selection_;
  const CompareSet& set_;
  std::vector<StationChoice> rows_;
};

}  // namespace mov::app
