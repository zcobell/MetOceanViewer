// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <cstdint>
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
///   provider's, and emits installed(source) for C++ (search, favorites
///   and recents rebuild from it) and the provider's *Installed NOTIFY for
///   QML (the map's source).
/// - The shown types start as view::default_shown_types (a session value,
///   §4.10) and change through set_shown() or a row's switch.
/// - The counts are those of the last box set_count_box() gave
///   (MapCamera's settled view): all recomputed then and for new shown
///   types, one provider's for its new layer. Each takes O(sqrt(n) + k) on
///   the GUI thread.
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

  /// Replaces P's layer with `layer`, recounts P, and emits
  /// installed(P::source) and P's *Installed signal. Null takes P's layer
  /// away, as before the first install: no GeoJSON, no counts (the map
  /// bench uses it to install a layer again).
  template <io::CatalogProvider P>
  void install(SharedLayer<P> layer);

  /// P's layer, or null before the first install.
  template <io::CatalogProvider P>
  [[nodiscard]] const SharedLayer<P>& layer() const noexcept {
    return std::get<SharedLayer<P>>(layers_);
  }

  /// The payload of `source`'s installed layer; null before its first
  /// install, or for a source that is no catalog provider. What a style
  /// layer draws is its row's source (view::catalog_layer_table).
  [[nodiscard]] const view::StationPayload* payload(
      core::DataSource source) const noexcept;

  /// Whether `ref` names a station of an installed catalog (a project
  /// station never does). A selection keeps its ref over a refresh; this
  /// says whether the station is still there to draw a ring on.
  [[nodiscard]] bool in_catalog(const view::StationRef& ref) const;

  /// The box to count in, the MapCamera's settled view: recounts.
  void set_count_box(const core::MercatorBox& box);

  [[nodiscard]] core::TypeSet shown() const noexcept { return shown_; }
  /// Shows `shown`: recounts and emits shownChanged(), unless it is shown
  /// already.
  void set_shown(core::TypeSet shown);

  /// P's counts in the count box; nullopt before a box or before P's
  /// layer.
  template <io::CatalogProvider P>
  [[nodiscard]] const std::optional<view::InViewCounts>& counts()
      const noexcept {
    return counts_[view::network_of<P>];
  }

  [[nodiscard]] StationTypeListModel* rows() noexcept { return &rows_; }
  [[nodiscard]] QString coopsGeoJson() const;
  [[nodiscard]] QString usgsGeoJson() const;
  [[nodiscard]] QString ndbcGeoJson() const;
  [[nodiscard]] QStringList shownTypes() const;
  /// The stations the map draws in the count box, every provider's
  /// (InViewCounts::drawn summed), for the map's description to screen
  /// readers (MapMarks::mapDescription, §5.6); nullopt while no provider's
  /// count is known.
  [[nodiscard]] std::optional<std::uint32_t> drawn_in_view() const noexcept;

 Q_SIGNALS:
  /// A provider's layer was installed (C++ consumers).
  void installed(mov::core::DataSource source);
  void coopsInstalled();
  void usgsInstalled();
  void ndbcInstalled();
  void shownChanged();
  /// The counts may have changed (a recount).
  void countsChanged();

 private:
  /// Recounts every installed layer in the box, and updates the rows.
  void recount();
  /// Recounts P's layer in the box (no row update).
  template <io::CatalogProvider P>
  void recount_one();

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
