// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <QObject>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>

#include "mov/app/catalog_refresher.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/network.hpp"
#include "mov/view/network_rows.hpp"

namespace mov::app {

/// Reads the stored USGS API key: a future that finishes with the key, or
/// with none when none is stored or it cannot be read. It may finish on
/// any thread, or never (a keychain waiting for the user): the startup
/// bounds the wait.
using UsgsKeyRead = std::function<QFuture<std::optional<providers::ApiKey>>()>;

/// A UsgsKeyRead that finds no key: the application's until the keychain
/// (W-K's SecretStore) joins the services.
[[nodiscard]] QFuture<std::optional<providers::ApiKey>> no_usgs_key();

/// What the startup needs of the services.
struct CatalogStartupServices {
  providers::CatalogStore& catalogs;
  /// Given the USGS key at step 3.
  providers::Network& network;
  /// "Now" for the staleness of the catalogs.
  Clock& clock;
  /// The key read's bound.
  TimerSource& timer_source;
  UsgsKeyRead read_usgs_key;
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

/// What the startup's key read gave.
enum class UsgsKeyStartup : std::uint8_t {
  found,
  none,       ///< none stored, or the read failed
  timed_out,  ///< no answer within CatalogStartup::key_bound
};

/// The startup of the station layers (docs/gui-design.md §4.5). The
/// composition calls start() once, when the window is first exposed, so no
/// request is made before the window shows (P14). Then:
///
/// 1. Each provider's catalog is loaded (CatalogStore::load, on the pool),
///    its layer built on the pool too, and installed in StationLayers on
///    the GUI thread. The USGS key is read, bounded by key_bound.
/// 2. Once the three installs and the key read have all ended (whichever
///    way), the startup's step 3: the Network gets the key; each installed
///    catalog that io::is_stale gets one background refresh
///    (CatalogRefresher); then settled(), after which the release check
///    may start (§4.11).
///
/// Nothing is sent before step 3. Nothing here is cancelled: a load is a
/// pool task, and the GUI continuations are dropped with this object.
/// GUI thread.
class CatalogStartup : public QObject {
  Q_OBJECT

 public:
  /// How long the key read may take before step 3 goes on without it.
  static constexpr std::chrono::seconds key_bound{5};

  /// The services, `layers` and `refresher` outlive the startup.
  CatalogStartup(CatalogStartupServices services, StationLayers& layers,
                 CatalogRefresher& refresher, QObject* parent = nullptr);
  CatalogStartup(const CatalogStartup&) = delete;
  CatalogStartup& operator=(const CatalogStartup&) = delete;
  CatalogStartup(CatalogStartup&&) = delete;
  CatalogStartup& operator=(CatalogStartup&&) = delete;
  ~CatalogStartup() override;

  /// Starts step 1; a second call does nothing.
  void start();

  /// Step 3 is done.
  [[nodiscard]] bool is_settled() const noexcept { return settled_; }
  /// The provider's load, or nullopt while it runs (or before start());
  /// `source` is a catalog provider.
  [[nodiscard]] const std::optional<CatalogLoad>& load(
      core::DataSource source) const;
  /// The key read's outcome, or nullopt while it runs.
  [[nodiscard]] std::optional<UsgsKeyStartup> usgs_key() const noexcept {
    return key_outcome_;
  }

 Q_SIGNALS:
  /// Step 3 is done: the key is set and the background refreshes started.
  void settled();

 private:
  template <io::CatalogProvider P>
  void load_layer();
  void read_key();
  void key_read(UsgsKeyStartup outcome, std::optional<providers::ApiKey> key);
  /// One of the four steps of step 1 ended: at the last, step 3.
  void step_done();
  void finish();
  template <io::CatalogProvider P>
  void refresh_if_stale(core::Time now);

  providers::CatalogStore* catalogs_;
  providers::Network* network_;
  Clock* clock_;
  StationLayers* layers_;
  CatalogRefresher* refresher_;
  UsgsKeyRead read_usgs_key_;
  std::unique_ptr<Timer> key_timer_;
  std::array<std::optional<CatalogLoad>, view::network_table.size()> loads_;
  std::optional<UsgsKeyStartup> key_outcome_;
  std::optional<providers::ApiKey> key_;
  int pending_ = 0;
  bool started_ = false;
  bool settled_ = false;
};

}  // namespace mov::app
