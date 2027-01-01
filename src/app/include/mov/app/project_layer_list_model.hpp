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
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "mov/app/geo_point.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/once_per_turn.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::app {

/// Layers to put in place of all others, with everything of theirs that takes
/// time in their size: how their rings nest, and the map's two sources. So make
/// it on the pool; ProjectLayerListModel::replace then takes no time. The
/// default one has no layer.
class PreparedLayers {
 public:
  explicit PreparedLayers(std::vector<ProjectLayer> layers = {});

  [[nodiscard]] std::span<const ProjectLayer> layers() const noexcept {
    return layers_;
  }

 private:
  friend class ProjectLayerListModel;

  std::vector<ProjectLayer> layers_;
  /// One for each layer.
  std::vector<view::LayerRings> rings_;
  QString geojson_;
  QString hwm_geojson_;
};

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
  /// Every layer's high-water marks, as one FeatureCollection of its own; each
  /// feature has its layer's view::project_property and its class
  /// (view::hwm_feature).
  Q_PROPERTY(QString hwmGeoJson READ hwmGeoJson NOTIFY hwmGeoJsonChanged FINAL)
  /// The feature property of each layer of marks that is shown.
  Q_PROPERTY(QStringList shownMarks READ shownMarks NOTIFY layersChanged FINAL)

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
    /// It is a layer of stations: it has a role, a color, units and a shift. If
    /// not, it is one of high-water marks: it has classes and a legend.
    HasStationsRole,
    /// It is used as a model run, not as observations.
    IsModelRole,
    /// Its shift, for the menu: "+0.12 m"; empty without one.
    ShiftRole,
    /// Its legend, a list of HwmLegendRow, in the display units; empty for a
    /// layer of stations. A role, not a model of its own, so that it changes in
    /// the same turn as the map's source.
    LegendRole,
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
  /// `Count` of them, for layers whose number is known only once they are read.
  template <std::size_t Count>
  [[nodiscard]] std::array<view::LayerId, Count> reserve_ids() {
    return [this]<std::size_t... I>(std::index_sequence<I...>) {
      // Its arguments named: Clang cannot deduce them of so many.
      return std::array<view::LayerId, Count>{((void)I, reserve_id())...};
    }(std::make_index_sequence<Count>{});
  }

  /// Adds `layer` at the end, shown, from the file called `name`; reserve_id
  /// gave the id its data were built for, and no layer has it. Emits
  /// layersChanged(); the map's source follows on the next turn.
  void add(const QString& name, StationLayer layer);
  void add(const QString& name, HwmLayer layer);
  /// The same of the stations of a file, as observations, in the next_color(),
  /// their series as they were read.
  void add(const QString& name, std::shared_ptr<const StationContent> data);
  /// The palette slot that the fewest layers have, the first of them.
  [[nodiscard]] view::PaletteSlot next_color() const;

  /// Removes row `row` (nothing for a row that is not there). Emits
  /// removed(id), then layersChanged().
  Q_INVOKABLE void remove(int row);
  /// Puts `next` in place of all layers, whose ids no layer has had: another
  /// session. One reset of the model, then the sources' signals, replaced() and
  /// layersChanged(), with the new sources in the same turn. No removed(): who
  /// holds a layer's id listens to replaced() too. Returns the layers that were
  /// here, for the caller to free where it may take time.
  [[nodiscard]] PreparedLayers replace(PreparedLayers next);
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
  /// Gives `layer` other classes (HwmLayer::classes). No signal: what is shown
  /// follows with set_payload. Nothing without such a layer of marks, here and
  /// below.
  void set_classes(view::LayerId layer, const core::ErrorClasses& classes);
  /// Shows a layer's marks as `sorted` by sort_marks, on the map and in the
  /// legend at once: hwmGeoJsonChanged(), then layersChanged(). Nothing when
  /// the layer has been given other classes since.
  void set_payload(const core::Shared<view::HwmPayload>& sorted);
  /// `classes` could not be had: `layer` keeps the ones it is shown in. Whether
  /// it was still to have them.
  [[nodiscard]] bool give_up_classes(view::LayerId layer,
                                     const core::ErrorClasses& classes);
  /// Has `layer` plotted as `settings` say: plotSettingsChanged().
  void set_plot_settings(view::LayerId layer,
                         const view::HwmPlotSettings& settings);
  /// The units the rows' texts are in: unitsChanged().
  void set_units(core::UnitSystem units);
  [[nodiscard]] core::UnitSystem units() const noexcept { return units_; }

  [[nodiscard]] int count() const noexcept {
    return static_cast<int>(now_.layers_.size());
  }
  [[nodiscard]] QString geoJson() const { return now_.geojson_; }
  [[nodiscard]] QVariantList mapLayers() const;
  [[nodiscard]] QString hwmGeoJson() const { return now_.hwm_geojson_; }
  [[nodiscard]] QStringList shownMarks() const;

  /// The layers, in row order.
  [[nodiscard]] std::span<const ProjectLayer> layers() const noexcept {
    return now_.layers_;
  }
  /// The layer `id`, or null when none has it (any more).
  [[nodiscard]] const ProjectLayer* find(view::LayerId id) const noexcept;
  /// The station `ref` names, or null when its layer is gone (a ref's
  /// position is always within its layer: the layer never changes).
  [[nodiscard]] const core::FileStation* station(
      const view::ProjectStationRef& ref) const noexcept;
  /// The mark `ref` names; nullopt when its layer is gone, or has no such mark.
  [[nodiscard]] std::optional<HwmAt> mark(
      const view::HwmRef& ref) const noexcept;
  /// The layer of marks that `key` names; null when it is gone, or has none.
  [[nodiscard]] const HwmLayer* marks(const LayerKey& key) const noexcept;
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
  void hwmGeoJsonChanged();
  /// A layer came, went, was shown or hidden, has another name or color, or
  /// shows other classes: QML's style, and C++'s pick, search, marks and
  /// Details.
  void layersChanged();
  /// units() are others.
  void unitsChanged();
  /// The lines of `layer` are drawn in another style: its series and their
  /// texts are the same.
  void lineStyleChanged(mov::view::LayerId layer);
  /// The settings of `layer`'s scatter plot are others.
  void plotSettingsChanged(mov::view::LayerId layer);
  /// What `layer` is used as, or what its series are, changed: another role,
  /// statement or shift. Whoever shows its series shows them again.
  void settingsChanged(mov::view::LayerId layer);
  /// Layer `id` was removed: AppState has the selection and the compare set
  /// let go of its stations (docs/chart-design.md §6.3 has the steps).
  void removed(mov::view::LayerId id);
  /// All layers are others: no id from before is of a layer any more
  /// (replace).
  void replaced();
  /// The map should show the box from `southWest` to `northEast`.
  void zoomRequested(mov::app::GeoPoint southWest,
                     mov::app::GeoPoint northEast);

 private:
  [[nodiscard]] const ProjectLayer* at(int row) const noexcept;
  /// The same, to change; and its stations, if it has any.
  [[nodiscard]] ProjectLayer* at(int row) noexcept;
  [[nodiscard]] StationLayer* stations_at(int row) noexcept;
  /// The marks of the layer `id`, to change; null without them.
  [[nodiscard]] HwmLayer* marks_in(view::LayerId id) noexcept;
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
  void join_source();
  void join_marks();
  /// Joins the source that `layer` is in again, on the next turn.
  void rejoin_source_of(const ProjectLayer& layer);

  PreparedLayers now_;
  core::UnitSystem units_ = core::UnitSystem::metric;
  std::uint32_t next_id_{1};
  OncePerTurn source_{*this, [this] { join_source(); }};
  OncePerTurn hwm_source_{*this, [this] { join_marks(); }};
};

}  // namespace mov::app
