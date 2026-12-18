// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Station catalogs (docs/providers-design.md §6.7, §7): the build from the
// provider's station list, and the store that loads the catalog in use
// (the snapshot compiled into the program, or the newer cache in the app's
// data directory) and refreshes it in the background.

#include <QFuture>
#include <QThread>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/warning.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/progress.hpp"

namespace mov::providers {

/// A catalog build's options: lenient and in the background (§5.6, §7).
[[nodiscard]] constexpr FetchOptions catalog_options() noexcept {
  return FetchOptions{.priority = fetch::Priority::background,
                      .strictness = fetch::Strictness::lenient,
                      .timeout = std::nullopt,
                      .retry = std::nullopt};
}

/// Builds a provider's catalog from its station list: CO-OPS the four
/// station lists then every station's datums.json (a station whose datums
/// failed is kept without a table; CatalogStore::refresh asks only some,
/// decision 89), USGS the map series of every site, NDBC
/// activestations.xml. The header's `generated` is the build's start
/// (whole seconds); its sources are the lists' URLs.
///
/// The Network must outlive the builder. `fetch` is a provider fetch: the
/// Network's thread only, kept and cancelled as data_providers.hpp says.
class CatalogBuilder {
 public:
  explicit CatalogBuilder(Network& network) : network_{&network} {}

  template <io::CatalogProvider P>
  [[nodiscard]] Head<Result<io::Catalog<P>>> fetch(
      FetchOptions options = catalog_options());

 private:
  Network* network_;
};

/// The catalog in use, and what loading it noticed.
template <io::CatalogProvider P>
struct Loaded {
  io::Chosen<P> chosen;
  /// The chosen catalog's reader warnings.
  std::vector<io::Warning> warnings;
  /// The cache that was there but is not valid (unparsable, future-dated,
  /// another provider's), reported once and ignored (§7).
  std::optional<io::Error> cache_error;
};

/// A lenient build lost units (UnitFailed) or chains (ChainStopped) of the
/// provider's list: it is not the whole list, so it does not replace the
/// catalog. A CO-OPS datums.json lost (fetch::DatumsPart) is not counted:
/// the station keeps its table (decision 89).
struct Incomplete {
  std::vector<fetch::UnitLabel> failed_units;
  friend bool operator==(const Incomplete&, const Incomplete&) = default;
};

/// A CO-OPS build with fewer than half as many stations with datum tables
/// as the catalog in use (rounded up): the datums.json exchanges failed
/// wholesale, which would take datum conversion away.
struct TooFewDatumTables {
  std::size_t current;
  std::size_t refreshed;
  friend constexpr bool operator==(TooFewDatumTables,
                                   TooFewDatumTables) = default;
};

/// Why a refresh left the catalog in use as it was.
using RefreshProblem = std::variant<fetch::Failure, io::RefreshRefused,
                                    Incomplete, TooFewDatumTables>;

/// A refreshed catalog that replaces the one in use, and whether writing it
/// to the cache failed (it is still the one to use, this session).
template <io::CatalogProvider P>
struct Accepted {
  std::shared_ptr<const io::Catalog<P>> catalog;
  std::optional<io::Error> write_error;
};

/// A refresh's outcome: the accepted catalog, or why the one in use stays;
/// and the build's warnings either way. A cancelled refresh has no
/// outcome: its future finishes cancelled. An owner that must hear of it
/// watches the future's value or cancel with a QFutureWatcher it owns, as
/// app::CatalogRefresher does: not with onCanceled(context, …) after a
/// then(context, …), which Qt runs on the context while it is destroyed
/// (docs/gui-design.md §3.4).
template <io::CatalogProvider P>
struct Refreshed {
  std::expected<Accepted<P>, RefreshProblem> outcome;
  fetch::Trail trail;
};

/// How the owner stops a refresh: cancel() stops the build, a job on the
/// Network's thread, unless it has finished; CatalogRefresh::settled then
/// finishes cancelled. Once the build has finished, cancel() does nothing:
/// the settle runs on, writes the cache, and its outcome arrives. On the
/// Network's thread (another ends the process: qFatal). Move-only; a
/// default RefreshStop stops nothing, and neither destroying one nor
/// assigning over it cancels anything.
class RefreshStop {
 public:
  RefreshStop() noexcept = default;
  RefreshStop(const RefreshStop&) = delete;
  RefreshStop& operator=(const RefreshStop&) = delete;
  RefreshStop(RefreshStop&& other) noexcept
      : build_{std::exchange(other.build_, std::nullopt)},
        thread_{other.thread_} {}
  RefreshStop& operator=(RefreshStop&& other) noexcept {
    build_ = std::exchange(other.build_, std::nullopt);
    thread_ = other.thread_;
    return *this;
  }
  ~RefreshStop() = default;

  void cancel();

 private:
  friend class CatalogStore;
  RefreshStop(QFuture<void> build, const QThread* thread) noexcept
      : build_{std::move(build)}, thread_{thread} {}

  /// The build's head; it has no parent, so cancelling it walks no chain.
  std::optional<QFuture<void>> build_;
  const QThread* thread_{nullptr};
};

/// A refresh under way (CatalogStore::refresh).
template <io::CatalogProvider P>
struct CatalogRefresh {
  RefreshStop stop;
  /// The build's progress, read-only ("3 of 9 requests"; progress.hpp):
  /// watch it on the Network's thread. The settle after the build reports
  /// none, so the last {n, n} can come before `settled` finishes.
  ProgressView progress;
  /// The outcome, decided (and written to the cache) on the pool once the
  /// build is done. Watch it with an owner-held QFutureWatcher and take the
  /// value with take_finished(); it is a pool future: never cancel it or a
  /// chain on it (stop is the way). It finishes cancelled, with no value,
  /// when stop cancelled the build.
  QFuture<Refreshed<P>> settled;
};

/// Loads and refreshes catalogs. The snapshot is the resource
/// `:/mov/stations/<provider>.json.gz` (data/stations/ in the source tree);
/// the cache is `<cache_dir>/<provider>.json`.
///
/// The Network must outlive the store. `load` and `refresh` are called on
/// the Network's thread only; the files are read and written on the pool.
class CatalogStore {
 public:
  CatalogStore(Network& network, std::filesystem::path cache_dir)
      : network_{&network}, cache_dir_{std::move(cache_dir)} {}

  /// QStandardPaths::AppLocalDataLocation/stations: the app and the CLI
  /// set the same organization and application names, so they share it.
  [[nodiscard]] static std::filesystem::path default_cache_dir();

  /// The catalog to start with, read off the GUI thread: the cache when it
  /// is valid and was generated strictly later than the snapshot, else the
  /// snapshot. An unreadable snapshot is the error (a build fault, an
  /// io::Error); a read that threw is OutOfMemory or TaskFailed.
  template <io::CatalogProvider P>
  [[nodiscard]] QFuture<std::expected<Loaded<P>, fetch::Error>> load() const;

  /// Builds a new catalog (as CatalogBuilder does, lenient, background;
  /// CO-OPS carries `current`'s datum tables forward and asks datums.json
  /// only for a station new to the catalog, one without a table, and a
  /// sixth of the rest, fetch::catalog::CarryForward, decision 89) and
  /// decides on the pool whether it replaces `current`. It does when the
  /// build is complete (no failed unit or chain of the lists; a lost
  /// datums.json keeps the station's table), io::accept_refresh takes
  /// it (generated later, at least half the stations) and, for CO-OPS, it
  /// has at least half the datum tables; then it is written to the cache
  /// atomically. Otherwise Refreshed says why not (RefreshProblem).
  /// `current` is shared, never copied, and must not be null (a null one
  /// ends the process: qFatal); the accepted catalog is made shared on the
  /// pool. Whether a refresh is due is io::is_stale's
  /// (the app runs it at most once per launch).
  template <io::CatalogProvider P>
  [[nodiscard]] CatalogRefresh<P> refresh(
      std::shared_ptr<const io::Catalog<P>> current);

  template <io::CatalogProvider P>
  [[nodiscard]] std::filesystem::path cache_path() const {
    return cache_dir_ / (std::string{core::to_token(P::source)} + ".json");
  }

 private:
  Network* network_;
  std::filesystem::path cache_dir_;
};

}  // namespace mov::providers
