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
#include <QVariantList>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "mov/app/geo_point.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/core/station.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// The project layers (docs/gui-design.md §1.3, §4.9, §6.6): the files
/// the user added, in the order they were added, each with its id, its
/// palette slot (the next free one, view::next_palette_slot) and whether
/// it is shown. One row per layer for the Data tab's "Projects"; for the
/// map, one GeoJSON source of every layer's stations (geoJson) and the
/// layers' ids, slots and visibility (mapLayers), from which the style
/// colors and filters them; for C++, the layers themselves (pick, search,
/// the station labels, Details).
///
/// The source joins the features each layer's build wrote once
/// (view::project_source): a copy linear in the layers' size, which
/// cannot fail, so a layer that is listed is drawn. Changes in one event
/// loop turn (a batch of adds) are joined once, on the next turn.
///
/// It hands out the layers' ids (reserve_id): an id is never given twice,
/// so a StationRef of a removed layer never names a later one.
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `ProjectLayerListModel`. Not final: QML's registration derives from it.
class ProjectLayerListModel : public QAbstractListModel {
  Q_OBJECT
  /// The number of layers (the Data tab's badge).
  Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)
  /// Every layer's stations, as one FeatureCollection; each feature has
  /// its layer's view::project_property. Empty-featured with no layer.
  Q_PROPERTY(QString geoJson READ geoJson NOTIFY geoJsonChanged FINAL)
  /// One map per layer, in row order, keyed by view::project_map_layer: the
  /// layer's feature property ("layer_7"), its palette slot and whether
  /// it is shown: what the map's style needs.
  Q_PROPERTY(QVariantList mapLayers READ mapLayers NOTIFY layersChanged FINAL)

 public:
  enum Role : int {
    NameRole = Qt::UserRole + 1,
    /// "12 stations · Jul 1 – Jul 3, 2015" (UTC).
    DetailRole,
    /// Its palette slot: an index into Tokens.projectPalette.
    SlotRole,
    ShownRole,
    /// Zoom to has a box to go to (the layer has stations).
    CanZoomRole,
  };
  Q_ENUM(Role)

  explicit ProjectLayerListModel(QObject* parent = nullptr);
  ProjectLayerListModel(const ProjectLayerListModel&) = delete;
  ProjectLayerListModel& operator=(const ProjectLayerListModel&) = delete;
  ProjectLayerListModel(ProjectLayerListModel&&) = delete;
  ProjectLayerListModel& operator=(ProjectLayerListModel&&) = delete;
  ~ProjectLayerListModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

  /// A new layer's id, never handed out before: the build of its data
  /// (build_project_layer) needs it before the layer is added.
  [[nodiscard]] view::LayerId reserve_id() noexcept;

  /// Adds the layer of `data` (built for `id`, which reserve_id gave and
  /// no layer has) at the end, shown, in the next palette slot. Emits
  /// layersChanged(); the map's source follows on the next turn.
  void add(view::LayerId id, std::shared_ptr<const ProjectLayerData> data);

  /// Removes row `row` (nothing for a row that is not there). Emits
  /// removed(id), then layersChanged().
  Q_INVOKABLE void remove(int row);
  /// Shows or hides row `row`. Emits layersChanged() when it changes.
  Q_INVOKABLE void setShown(int row, bool shown);
  /// Asks the map to show row `row`'s stations: zoomRequested with its
  /// box (nothing for a layer without stations).
  Q_INVOKABLE void zoomTo(int row);

  [[nodiscard]] int count() const noexcept {
    return static_cast<int>(layers_.size());
  }
  [[nodiscard]] QString geoJson() const { return geojson_; }
  [[nodiscard]] QVariantList mapLayers() const;

  /// The layers, in row order.
  [[nodiscard]] std::span<const ProjectLayer> layers() const noexcept {
    return layers_;
  }
  /// The layer `id`, or null when none has it (any more).
  [[nodiscard]] const ProjectLayer* find(view::LayerId id) const noexcept;
  /// The station `ref` names, or null when its layer is gone (a ref's
  /// position is always within its layer: the layer never changes).
  [[nodiscard]] const core::FileStation* station(
      const view::ProjectStationRef& ref) const noexcept;

 Q_SIGNALS:
  void countChanged();
  void geoJsonChanged();
  /// A layer came, went, or was shown or hidden (mapLayers changed): QML's
  /// style, and C++'s pick, search, marks and Details.
  void layersChanged();
  /// Layer `id` was removed: AppState has the selection and the compare set
  /// let go of its stations (docs/chart-design.md §6.3 has the steps).
  void removed(mov::view::LayerId id);
  /// The map should show the box from `southWest` to `northEast`.
  void zoomRequested(mov::app::GeoPoint southWest,
                     mov::app::GeoPoint northEast);

 private:
  [[nodiscard]] const ProjectLayer* at(int row) const noexcept;
  /// Joins the source again on the next turn, once for every change made
  /// in this one.
  void rejoin_source();
  void join_source();

  std::vector<ProjectLayer> layers_;
  std::uint32_t next_id_{1};
  QString geojson_;
  /// A join is due on the next turn.
  bool join_due_ = false;
};

}  // namespace mov::app
