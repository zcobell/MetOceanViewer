// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <tuple>
#include <utility>

#include "mov/app/network_tree_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/type_list.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/country.hpp"
#include "mov/view/in_view.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/network_tree.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/type_states.hpp"

namespace mov::app {

/// Each catalog provider's counts in view; nullopt while not known (no
/// layer installed, or no view settled yet).
using NetworkCounts = view::PerNetwork<std::optional<view::InViewCounts>>;

/// One catalog provider's map source (docs/gui-design.md §5.2): the GeoJSON
/// of its installed layer, empty before the first install. StationLayers
/// holds one per catalog provider (StationLayers::source, by the
/// provider's token), and the map's style binds a GeoJSON source to each,
/// so the style names no provider. GUI thread. Registered for QML by ui as
/// the uncreatable type `LayerSource`. Not final: QML's registration
/// derives from it.
class LayerSource : public QObject {
  Q_OBJECT
  /// The installed layer's GeoJSON; empty before the first install.
  Q_PROPERTY(QString geoJson READ geoJson NOTIFY geoJsonChanged FINAL)

 public:
  explicit LayerSource(QObject* parent);
  LayerSource(const LayerSource&) = delete;
  LayerSource& operator=(const LayerSource&) = delete;
  LayerSource(LayerSource&&) = delete;
  LayerSource& operator=(LayerSource&&) = delete;
  ~LayerSource() override;

  [[nodiscard]] const QString& geoJson() const noexcept { return geojson_; }

  /// Takes the new layer's GeoJSON and emits geoJsonChanged, even when it
  /// is the same text (a layer installed again).
  void set_geojson(QString geojson);

 Q_SIGNALS:
  void geoJsonChanged();

 private:
  QString geojson_;
};

/// The catalog station layers (docs/gui-design.md §5.2, §6.6): each
/// provider's installed layer (catalog, payload, GeoJSON), the station types
/// the user shows, and the counts in view per type, with the Data panel's
/// network tree (network_tree(): its rows, open groups and filter). GUI thread;
/// what it holds is shared read-only, so a layer handed out stays valid
/// after another replaces it.
///
/// - install() puts a layer built on a worker (build_layer) in place of the
///   provider's, and emits installed(source) for C++ (search, favorites
///   and recents rebuild from it) and its LayerSource's geoJsonChanged for
///   QML (the map's source).
/// - The shown types start as a first run's: view::default_shown_types, but
///   with networks in two regions or more only the home region's
///   (view::NetworkTree::start_shown). A later start sets the ones the user
///   left (show_saved(): AppState, `state/networkTypes`; a session's). They
///   change through set_shown() or a row's eye or switch.
/// - The counts are those of the last box set_count_box() gave
///   (MapCamera's settled view): all recomputed then and for new shown
///   types, one provider's for its new layer. Each takes O(sqrt(n) + k) on
///   the GUI thread.
///
/// Registered for QML by ui as the uncreatable type `StationLayers`. Not
/// final: QML's registration derives from it.
class StationLayers : public QObject {
  Q_OBJECT
  /// The Data panel's network tree.
  Q_PROPERTY(mov::app::NetworkTreeListModel* networkTree READ network_tree
                 CONSTANT FINAL)
  /// The tokens of the shown types, for the style layers' filters.
  Q_PROPERTY(QStringList shownTypes READ shownTypes NOTIFY shownChanged FINAL)

 public:
  /// With no home country: the regions A–Z, every network's defaults.
  explicit StationLayers(QObject* parent = nullptr);
  /// `home`: the system locale's country (locale_country). Its region is
  /// first in the Data panel, and a first run shows that region's networks.
  explicit StationLayers(std::optional<view::CountryCode> home,
                         QObject* parent = nullptr);
  StationLayers(const StationLayers&) = delete;
  StationLayers& operator=(const StationLayers&) = delete;
  StationLayers(StationLayers&&) = delete;
  StationLayers& operator=(StationLayers&&) = delete;
  ~StationLayers() override;

  /// Replaces P's layer with `layer`, recounts P, and emits
  /// installed(P::source) and P's LayerSource's geoJsonChanged. Null takes
  /// P's layer away, as before the first install: no GeoJSON, no counts
  /// (the map bench uses it to install a layer again).
  template <io::CatalogProvider P>
  void install(SharedLayer<P> layer);

  /// P's layer, or null before the first install.
  template <io::CatalogProvider P>
  [[nodiscard]] const SharedLayer<P>& layer() const noexcept {
    return std::get<SharedLayer<P>>(layers_);
  }

  /// P's catalog cannot be read, and none is to come at once: what waits for it
  /// goes on without. Emits gaugesChanged(). Nothing where a layer is
  /// installed.
  template <io::CatalogProvider P>
  void set_unavailable();
  /// The gauges of every network, or why there are none (yet).
  [[nodiscard]] view::Gauges gauges() const;

  /// The payload of `network`'s installed layer; null before its first
  /// install. What a style layer draws is its row's network
  /// (view::layer_network).
  [[nodiscard]] const view::StationPayload* payload(
      view::Network network) const noexcept;

  /// The box to count in, the MapCamera's settled view: recounts.
  void set_count_box(const core::MercatorBox& box);

  [[nodiscard]] core::TypeSet shown() const noexcept { return shown_; }
  /// Shows `shown`: recounts and emits shownChanged(), unless it is shown
  /// already.
  void set_shown(core::TypeSet shown);
  /// Shows the types as `saved` has them, and one it lacks as on a first run
  /// (view::NetworkTree::saved_shown).
  void show_saved(const view::TypeStates& saved);

  /// P's counts in the count box; nullopt before a box or before P's
  /// layer.
  template <io::CatalogProvider P>
  [[nodiscard]] const std::optional<view::InViewCounts>& counts()
      const noexcept {
    return counts_[view::network_of<P>];
  }

  [[nodiscard]] NetworkTreeListModel* network_tree() noexcept {
    return &network_tree_;
  }

  /// The map source of the catalog provider whose token (core::to_token)
  /// is `token`, as StationStyle's sources name them, or null for a token
  /// no catalog provider has. Owned here.
  [[nodiscard]] Q_INVOKABLE mov::app::LayerSource* source(const QString& token);
  /// P's map source.
  template <io::CatalogProvider P>
  [[nodiscard]] const LayerSource& source() const noexcept {
    return sources_[view::network_of<P>];
  }
  [[nodiscard]] QStringList shownTypes() const;
  /// The stations the map draws in the count box, every provider's
  /// (InViewCounts::drawn summed), for the map's description to screen
  /// readers (MapMarks::mapDescription, §5.6); nullopt while no provider's
  /// count is known.
  [[nodiscard]] std::optional<std::uint32_t> drawn_in_view() const noexcept;

 Q_SIGNALS:
  /// A provider's layer was installed (C++ consumers).
  void installed(mov::core::DataSource source);
  /// gauges() are others: a layer came, or none is to come. Before
  /// installed(), so that whoever hears that finds the pairs up to date.
  void gaugesChanged();
  void shownChanged();
  /// The counts may have changed (a recount).
  void countsChanged();

 private:
  explicit StationLayers(view::NetworkTree tree, QObject* parent);

  /// Recounts every installed layer in the box, and updates the rows.
  void recount();
  /// Gives the rows the shown types and the counts.
  void update_rows();
  /// Recounts P's layer in the box (no row update).
  template <io::CatalogProvider P>
  void recount_one();

  core::apply_types<core::map_types<core::AppNetworks, SharedLayer>, std::tuple>
      layers_;
  /// No layer of it, and none is to come.
  view::PerNetwork<bool> unavailable_;
  /// Each parented to this (QML never owns one).
  view::PerNetwork<LayerSource> sources_;
  core::TypeSet shown_;
  std::optional<core::MercatorBox> box_;
  NetworkCounts counts_;
  NetworkTreeListModel network_tree_;
};

}  // namespace mov::app
