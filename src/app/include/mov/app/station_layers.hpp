// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <optional>
#include <tuple>

#include "mov/app/provider_layer.hpp"
#include "mov/app/station_type_list_model.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/in_view.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// The catalog station layers (docs/gui-design.md §5.2, §6.6): each
/// provider's installed layer (catalog, payload, GeoJSON), the station types
/// the user shows, and the counts in view per type, with the Data tab's rows
/// (rows()). GUI thread; what it holds is shared read-only, so a layer
/// handed out stays valid after another replaces it.
///
/// - install() puts a layer built on a worker (build_layer) in place of the
///   provider's, and emits the provider's *Installed signal: the map glue
///   (the source), search, favorites and recents rebuild from it.
/// - The shown types start as view::default_shown_types (a session value,
///   §4.10) and change through set_shown() or a row's switch.
/// - The counts are those of the last view set_view() gave (MapCamera's
///   settled view): recomputed then, for a new layer, and for new shown
///   types. Each takes O(sqrt(n) + k) on the GUI thread.
///
/// Registered for QML by ui as the uncreatable type `StationLayers`. Not
/// final: QML's registration derives from it.
class StationLayers : public QObject {
  Q_OBJECT
  /// The Data tab's network rows.
  Q_PROPERTY(mov::app::StationTypeListModel* rows READ rows CONSTANT FINAL)
  /// Each provider's GeoJSON source (empty until its layer is installed).
  Q_PROPERTY(QString coopsGeoJson READ coopsGeoJson NOTIFY coopsInstalled FINAL)
  Q_PROPERTY(QString usgsGeoJson READ usgsGeoJson NOTIFY usgsInstalled FINAL)
  Q_PROPERTY(QString ndbcGeoJson READ ndbcGeoJson NOTIFY ndbcInstalled FINAL)
  /// The tokens of the shown types, for the style layers' filters.
  Q_PROPERTY(QStringList shownTypes READ shownTypes NOTIFY shownChanged FINAL)

 public:
  explicit StationLayers(QObject* parent = nullptr);
  StationLayers(const StationLayers&) = delete;
  StationLayers& operator=(const StationLayers&) = delete;
  StationLayers(StationLayers&&) = delete;
  StationLayers& operator=(StationLayers&&) = delete;
  ~StationLayers() override;

  /// Replaces P's layer with `layer` (not null), recounts, and emits P's
  /// *Installed signal.
  template <io::CatalogProvider P>
  void install(SharedLayer<P> layer);

  /// P's layer, or null before the first install.
  template <io::CatalogProvider P>
  [[nodiscard]] const SharedLayer<P>& layer() const noexcept {
    return std::get<SharedLayer<P>>(layers_);
  }

  /// Whether `ref` names a station of an installed catalog (a project
  /// station never does). A selection keeps its ref over a refresh; this
  /// says whether the station is still there to draw a ring on.
  [[nodiscard]] bool in_catalog(const view::StationRef& ref) const;

  /// The view to count in, the MapCamera's settled box: recounts.
  void set_view(const core::MercatorBox& box);

  [[nodiscard]] core::TypeSet shown() const noexcept { return shown_; }
  /// Shows `shown`: recounts and emits shownChanged(), unless it is shown
  /// already.
  void set_shown(core::TypeSet shown);

  /// The source's counts in the last view; nullopt before a view, or before
  /// the source's layer, or for a source that is not a catalog provider.
  [[nodiscard]] std::optional<view::InViewCounts> counts(
      core::DataSource source) const;

  [[nodiscard]] StationTypeListModel* rows() noexcept { return &rows_; }
  [[nodiscard]] QString coopsGeoJson() const;
  [[nodiscard]] QString usgsGeoJson() const;
  [[nodiscard]] QString ndbcGeoJson() const;
  [[nodiscard]] QStringList shownTypes() const;

 Q_SIGNALS:
  void coopsInstalled();
  void usgsInstalled();
  void ndbcInstalled();
  void shownChanged();

 private:
  /// Recounts every installed layer in the view, and updates the rows.
  void recount();

  std::tuple<SharedLayer<core::provider::Coops>,
             SharedLayer<core::provider::Usgs>,
             SharedLayer<core::provider::Ndbc>>
      layers_;
  core::TypeSet shown_;
  std::optional<core::MercatorBox> box_;
  NetworkCounts counts_;
  StationTypeListModel rows_;
};

}  // namespace mov::app
