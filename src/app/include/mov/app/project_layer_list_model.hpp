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
#include <QVariantList>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <vector>

#include "mov/app/geo_point.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::app {

/// The project layers (docs/gui-design.md §1.3, §4.9, §6.6): the files
/// the user added, in the order they were added, and what the user says of
/// each. One row per layer for the Data panel's "Projects"; for the
/// map, one GeoJSON source of every layer's stations (geoJson) and the
/// layers' ids, colors and visibility (mapLayers), from which the style
/// colors and filters them; for C++, the layers themselves (pick, search,
/// the station labels, Details).
///
/// The source joins the features each layer's build wrote once
/// (view::project_source): linear in the layers' size, and it
/// cannot fail, so a layer that is listed is drawn. Changes in one event
/// loop turn (a batch of adds) are joined once, on the next turn.
///
/// Where several shown layers have a station at one position, their rings
/// nest (view::nest_rings): worked out as soon as a layer comes, goes, is
/// shown or is hidden, so that a click never waits for the source.
///
/// It hands out the layers' ids (reserve_id): an id is never given twice,
/// so a StationRef of a removed layer never names a later one.
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `ProjectLayerListModel`. Not final: QML's registration derives from it.
class ProjectLayerListModel : public QAbstractListModel {
  Q_OBJECT
  /// The number of layers (the Data panel's badge).
  Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)
  /// Every layer's stations, as one FeatureCollection; each feature has
  /// its layer's view::project_property. Empty-featured with no layer.
  Q_PROPERTY(QString geoJson READ geoJson NOTIFY geoJsonChanged FINAL)
  /// One map per layer, in row order, keyed by view::project_map_layer: the
  /// layer's feature property ("layer_7"), its color (LayerColor) and whether
  /// it is shown: what the map's style needs. A layer of marks has none.
  Q_PROPERTY(QVariantList mapLayers READ mapLayers NOTIFY layersChanged FINAL)

 public:
  enum Role : int {
    NameRole = Qt::UserRole + 1,
    /// "Model · NAVD88", "Observations · raised 0.12 m" (layer_words).
    DetailRole,
    /// "12 stations · Jul 1 – Jul 3, 2015" (UTC); "116 marks · 13 dry".
    FactsRole,
    /// "3 of 120 stations lie under later layers"; empty when all are drawn.
    CoveredRole,
    /// All of these three in one text, for a screen reader.
    SpokenRole,
    /// Its LayerKey: what a dialog holds, which stays when rows go.
    LayerKeyRole,
    /// Its LayerColor; none for a layer of marks.
    LayerColorRole,
    /// The row of its view::LineStyle among view::line_styles; 0, solid, for a
    /// layer of marks, which has no lines.
    LineStyleRole,
    /// Its lines are all predicted tides, which keep their short dashes: it has
    /// no line style to choose.
    OnlyPredictionsRole,
    ShownRole,
    /// Zoom to has a box to go to (the layer is not empty).
    CanZoomRole,
    /// It is a layer of stations: it has a role, a color, units and a shift.
    HasStationsRole,
    /// It is used as a model run, not as observations.
    IsModelRole,
    /// Its shift, for the menu: "+0.12 m"; empty without one.
    ShiftRole,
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
  /// (build_station_content) needs it before the layer is added.
  [[nodiscard]] view::LayerId reserve_id() noexcept;

  /// Adds `layer` at the end, shown; reserve_id gave the id its data were
  /// built for, and no layer has it. Emits layersChanged(); the map's source
  /// follows on the next turn.
  void add(QString name, StationLayer layer);
  /// The same of a layer of marks, whose data know no id.
  void add(view::LayerId id, QString name, MarkLayer layer);
  /// The same of the stations of a file, as observations, in the next_color(),
  /// their series as they were read.
  void add(QString name, std::shared_ptr<const StationContent> data);
  /// The palette slot that the fewest layers have, the first of them.
  [[nodiscard]] view::PaletteSlot next_color() const;

  /// Removes row `row` (nothing for a row that is not there). Emits
  /// removed(id), then layersChanged().
  Q_INVOKABLE void remove(int row);
  /// Shows or hides row `row`. Emits layersChanged() when it changes.
  Q_INVOKABLE void setShown(int row, bool shown);
  /// Asks the map to show row `row`'s stations: zoomRequested with its
  /// box (nothing for a layer without stations).
  Q_INVOKABLE void zoomTo(int row);
  // Of a row that is not there, and of a layer of marks where that has no such
  // thing, each of these changes nothing.
  /// Names the layer; a blank name is no name, and changes nothing.
  Q_INVOKABLE void rename(const mov::app::LayerKey& layer, const QString& name);
  /// Its name; empty for a layer that is not there.
  Q_INVOKABLE [[nodiscard]] QString nameOf(
      const mov::app::LayerKey& layer) const;
  /// Colors row `row` with a slot of Tokens.projectPalette, or with a color of
  /// the user's own ("#rrggbb").
  Q_INVOKABLE void setPaletteSlot(int row, int slot);
  Q_INVOKABLE void setOwnColor(int row, const QString& color);
  /// Draws the lines of row `row` in that style of view::line_styles. Nothing
  /// for a style that is not there.
  Q_INVOKABLE void setLineStyle(int row, int style);
  /// Uses row `row` as a model run, or as observations.
  Q_INVOKABLE void setModel(int row, bool model);

  /// Sets what the user says of `layer`'s series, and how they are shifted.
  /// Nothing changes, and it says why, when they do not fit its file. Nothing
  /// to do, and no error, without such a layer of stations.
  [[nodiscard]] std::expected<void, core::SettingsError> set_series(
      view::LayerId layer, core::SeriesSettings::Fields series);
  /// The units the rows' texts are in.
  void set_units(core::UnitSystem units);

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
  /// How the lines of station `ref` are drawn: as its layer's. Solid for a
  /// catalog's, and for one whose layer is gone.
  [[nodiscard]] view::LineStyle line_style(
      const view::StationRef& ref) const noexcept;
  /// The rings of `layer`'s stations as they are drawn; empty while each
  /// stands alone, and for a layer that is hidden or not there.
  [[nodiscard]] std::span<const view::RingPlace> rings(
      view::LayerId layer) const noexcept;

 Q_SIGNALS:
  void countChanged();
  void geoJsonChanged();
  /// A layer came, went, was shown or hidden, or has another name or color:
  /// QML's style, and C++'s pick, search, marks and Details.
  void layersChanged();
  /// The lines of `layer` are drawn in another style: its series and their
  /// texts are the same.
  void lineStyleChanged(mov::view::LayerId layer);
  /// What `layer` is used as, or what its series are, changed: another role,
  /// statement or shift. Whoever shows its series shows them again.
  void settingsChanged(mov::view::LayerId layer);
  /// Layer `id` was removed: AppState has the selection and the compare set
  /// let go of its stations (docs/chart-design.md §6.3 has the steps).
  void removed(mov::view::LayerId id);
  /// The map should show the box from `southWest` to `northEast`.
  void zoomRequested(mov::app::GeoPoint southWest,
                     mov::app::GeoPoint northEast);

 private:
  [[nodiscard]] const ProjectLayer* at(int row) const noexcept;
  /// The same, to change; and its stations, if it has any.
  [[nodiscard]] ProjectLayer* at(int row) noexcept;
  [[nodiscard]] StationLayer* stations_at(int row) noexcept;
  /// The row of the layer `key` names; -1 without it.
  [[nodiscard]] int row_of(const LayerKey& key) const noexcept;
  void append(ProjectLayer layer);
  void set_color(int row, view::LayerColor color);
  /// Row `row`'s texts of its settings changed.
  void tell_row(int row, const QList<int>& roles);
  /// The rows' texts of their rings, if any `changed`.
  void tell_rings(bool changed);
  /// Works the nested rings out again; whether one is another now.
  bool nest();
  /// Joins the source again on the next turn, once for every change made
  /// in this one.
  void rejoin_source();
  void join_source();

  std::vector<ProjectLayer> layers_;
  /// One for each layer.
  std::vector<view::LayerRings> rings_;
  core::UnitSystem units_ = core::UnitSystem::metric;
  std::uint32_t next_id_{1};
  QString geojson_;
  /// A join is due on the next turn.
  bool join_due_ = false;
};

}  // namespace mov::app
