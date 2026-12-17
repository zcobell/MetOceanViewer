// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QVariant>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>

#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/view/in_view.hpp"
#include "mov/view/network_rows.hpp"

namespace mov::app {

/// Each catalog provider's counts in view, indexed by view::network_of<P>;
/// nullopt while not known (no layer installed, or no view settled yet).
using NetworkCounts =
    std::array<std::optional<view::InViewCounts>, view::network_table.size()>;

/// The Data tab's "Observation networks" rows (docs/gui-design.md §6.6):
/// the rows of view::network_rows, each provider with its switch and its
/// count in view, then its types with theirs. A projection of the shown
/// types and the counts StationLayers holds, which it pushes with update();
/// a switch the user flips goes back to StationLayers as the new shown
/// types. A row emits dataChanged only for the roles whose value changed.
/// Registered for QML by ui as the uncreatable type `StationTypeListModel`.
/// GUI thread. Not final: QML's registration derives from it.
class StationTypeListModel : public QAbstractListModel {
  Q_OBJECT

 public:
  enum Role : int {
    /// The provider's token ("noaa_coops", "usgs", "ndbc").
    ProviderRole = Qt::UserRole + 1,
    /// The type's token ("water_level", ...); empty on a provider row.
    TypeRole,
    /// The row's name: the provider's or the type's.
    LabelRole,
    /// A provider row (with its types' rows under it).
    IsProviderRole,
    /// The switch is on: the type is shown; for a provider, all its types.
    ShownRole,
    /// A provider row with some of its types shown, not all.
    PartlyShownRole,
    /// Stations in view: of the type; for a provider, the stations drawn
    /// (each once). Undefined in QML while the count is not known.
    /// A type row counts its type's stations even while its switch is off
    /// (what switching it on would draw). A provider row is not the sum of
    /// its type rows: a station with two types counts once, and only if a
    /// shown type draws it.
    InViewRole,
    /// Whether InViewRole is known: the layer is installed and a view has
    /// settled.
    CountKnownRole,
  };

  /// What the user's switch asks: the shown types after the flip.
  using EditShown = std::function<void(core::TypeSet)>;

  StationTypeListModel(core::TypeSet shown, EditShown on_edit,
                       QObject* parent = nullptr);
  StationTypeListModel(const StationTypeListModel&) = delete;
  StationTypeListModel& operator=(const StationTypeListModel&) = delete;
  StationTypeListModel(StationTypeListModel&&) = delete;
  StationTypeListModel& operator=(StationTypeListModel&&) = delete;
  ~StationTypeListModel() override;

  /// The shown types and the counts now.
  void update(core::TypeSet shown, const NetworkCounts& counts);

  /// The user flipped the switch of `row` to `on`: passes the shown types
  /// that makes (view::with_row) to the editor. An index that is not a row
  /// is ignored.
  Q_INVOKABLE void setShown(int row, bool on);

  // No default arguments on overrides: a call through the model's own
  // type names them; one through QAbstractItemModel gets Qt's.
  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 private:
  /// What a row shows that changes: compared before and after update().
  struct Values {
    bool shown;
    bool partly_shown;
    /// nullopt while not known.
    std::optional<std::uint32_t> in_view;
    friend bool operator==(const Values&, const Values&) = default;
  };
  [[nodiscard]] Values values(const view::NetworkRow& row) const;

  core::TypeSet shown_;
  NetworkCounts counts_;
  EditShown on_edit_;
};

}  // namespace mov::app
