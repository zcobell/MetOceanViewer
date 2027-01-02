// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <QFutureWatcher>
#include <QObject>
#include <array>
#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <tuple>

#include "mov/app/catalog_refresher.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/type_list.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/view/network_table.hpp"

namespace mov::app {

/// How a network's layer is built: finishes with a value, as
/// build_layer_on_pool does.
template <io::CatalogProvider P>
using LayerBuilder = std::function<QFuture<LayerBuild<P>>(
    std::shared_ptr<const io::Catalog<P>>)>;
using LayerBuilders =
    core::apply_types<core::map_types<core::AppNetworks, LayerBuilder>,
                      std::tuple>;
/// build_layer_on_pool of each network.
[[nodiscard]] LayerBuilders layers_on_pool();

/// What the startup needs of the services.
struct CatalogStartupServices {
  providers::CatalogStore& catalogs;
  /// "Now" for the staleness of the catalogs.
  Clock& clock;
  /// The key step the gate waits for (usgs_key.hpp).
  UsgsKeyStep usgs_key_step;
  /// Where a key the step finds goes, whenever it is found.
  UsgsKeySink on_usgs_key;
  /// Another in a test of a build that fails.
  LayerBuilders build_layers = layers_on_pool();
};

/// What loading a provider's catalog left behind (docs/gui-design.md §4.5),
/// for Settings › Data sources: logged, never a toast.
struct CatalogLoadReport {
  /// The snapshot compiled into the program, or the newer cache.
  io::CatalogOrigin origin;
  /// The chosen catalog's reader warnings.
  std::size_t warnings;
  /// The cache that was there but did not read (the snapshot is used).
  std::optional<io::Error> cache_error;
};

/// A provider's load: its report, or why no catalog was loaded (an
/// unreadable snapshot, a build fault; or the load or the layer build ran
/// out of memory). Without a catalog the provider has no layer this
/// session.
using CatalogLoad = std::expected<CatalogLoadReport, fetch::Error>;

/// The startup of the station layers (docs/gui-design.md §4.5). The
/// composition calls start() once, when the window has drawn its first
/// frame, so no request is made before the window shows (P14). Three
/// phases:
///
/// 1. **Load.** Each provider's catalog is loaded (CatalogStore::load, on
///    the pool), its layer built on the pool (build_layer_on_pool) and
///    installed in StationLayers on the GUI thread. The USGS key step
///    starts beside them.
/// 2. **Gate.** The startup waits for every provider's load and the end of the
///    key step, whichever way each ends. The step bounds itself; a key it
///    finds goes to the sink, not here, so a key that arrives after the
///    gate is applied all the same (decision 95).
/// 3. **Go online.** Each installed catalog that io::is_stale gets one
///    background refresh (CatalogRefresher); then ready(), after which the
///    release check may start (§4.11).
///
/// Nothing is sent before phase 3. Nothing here is cancelled: a load is a
/// pool task, and the GUI continuations and the key step's watcher are
/// dropped with this object. GUI thread.
class CatalogStartup : public QObject {
  Q_OBJECT

 public:
  /// The services, `layers` and `refresher` outlive the startup.
  CatalogStartup(CatalogStartupServices services, StationLayers& layers,
                 CatalogRefresher& refresher, QObject* parent = nullptr);
  CatalogStartup(const CatalogStartup&) = delete;
  CatalogStartup& operator=(const CatalogStartup&) = delete;
  CatalogStartup(CatalogStartup&&) = delete;
  CatalogStartup& operator=(CatalogStartup&&) = delete;
  ~CatalogStartup() override;

  /// Starts phase 1; a second call does nothing.
  void start();

  /// Phase 3 is done.
  [[nodiscard]] bool is_ready() const noexcept { return ready_; }
  /// P's load, or nullopt while it runs (or before start()).
  template <io::CatalogProvider P>
  [[nodiscard]] const std::optional<CatalogLoad>& load_report() const noexcept {
    return loads_[view::network_of<P>];
  }
  /// The key step has ended.
  [[nodiscard]] bool key_step_ended() const noexcept { return key_step_ended_; }

 Q_SIGNALS:
  /// Phase 3 is done: the background refreshes have started.
  void ready();

 private:
  template <io::CatalogProvider P>
  void load_layer();
  template <io::CatalogProvider P>
  void loaded(CatalogLoad load);
  void start_key_step();
  void on_key_step_ended();
  /// One wait of the gate ended: at the last, go_online().
  void gate_step_done();
  void go_online();
  template <io::CatalogProvider P>
  void refresh_if_stale(core::Time now);

  providers::CatalogStore* catalogs_;
  Clock* clock_;
  StationLayers* layers_;
  CatalogRefresher* refresher_;
  UsgsKeyStep usgs_key_step_;
  UsgsKeySink on_usgs_key_;
  LayerBuilders build_layers_;
  QFutureWatcher<void> key_step_;
  view::PerNetwork<std::optional<CatalogLoad>> loads_;
  std::size_t gate_pending_ = 0;
  bool started_ = false;
  bool key_step_ended_ = false;
  bool ready_ = false;
};

}  // namespace mov::app
