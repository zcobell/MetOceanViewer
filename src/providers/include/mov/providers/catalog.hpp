// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Station catalogs (docs/providers-design.md §6.7, §7): the build from the
// provider's station list, and the store that loads the catalog in use
// (the snapshot compiled into the program, or the newer cache in the app's
// data directory) and refreshes it in the background.

#include <QFuture>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/warning.hpp"
#include "mov/providers/network.hpp"

namespace mov::providers {

/// A catalog build's options: lenient and in the background (§5.6, §7).
[[nodiscard]] constexpr FetchOptions catalog_options() noexcept {
  return FetchOptions{.priority = fetch::Priority::background,
                      .strictness = fetch::Strictness::lenient,
                      .timeout = std::nullopt,
                      .retry = std::nullopt};
}

/// Builds a provider's catalog from its station list: CO-OPS the four
/// station lists then each station's datums.json (a station whose datums
/// failed is kept without a table), USGS the map series of every site, NDBC
/// activestations.xml. The header's `generated` is the build's start
/// (whole seconds); its sources are the lists' URLs.
///
/// The Network must outlive the builder. `fetch` is a provider fetch: the
/// Network's thread only, held and cancelled as data_providers.hpp says.
class CatalogBuilder {
 public:
  explicit CatalogBuilder(Network& network) : network_{&network} {}

  template <io::CatalogProvider P>
  [[nodiscard]] QFuture<Result<io::Catalog<P>>> fetch(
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

/// A lenient build lost units (UnitFailed) or chains (ChainStopped): it is
/// not the provider's whole list, so it does not replace the catalog.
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

/// A refresh: the catalog now in use (accepted over the current one), or
/// why the old one stays; whether writing it to the cache failed (the
/// accepted catalog is still the one to use, this session); and the
/// fetch's warnings either way.
template <io::CatalogProvider P>
struct Refreshed {
  std::expected<io::Catalog<P>, RefreshProblem> catalog;
  std::optional<io::Error> write_error;
  fetch::Trail trail;
};

/// A refresh under way (CatalogStore::refresh): two futures, because they
/// are held differently (docs/gui-design.md §3.4, §4.5).
template <io::CatalogProvider P>
struct CatalogRefresh {
  /// The build, the head of the refresh: a job on the Network's thread.
  /// To stop the refresh, cancel_unfinished(build) (chain.hpp); that
  /// cancels the job, and `settled` then finishes cancelled. Never read:
  /// its value goes to the settle.
  QFuture<void> build;
  /// The outcome, decided (and written to the cache) on the pool once the
  /// build is done. Consume it with then(context, f) and take_finished();
  /// never cancel it or a chain on it. It finishes cancelled, with no
  /// value, when the build was cancelled; a cancel that comes after the
  /// build finished stops nothing, and the outcome still arrives.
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

  /// Builds a new catalog (CatalogBuilder, lenient, background) and
  /// decides on the pool whether it replaces `current`. It does when the
  /// build is complete (no failed unit or chain), io::accept_refresh takes
  /// it (generated later, at least half the stations) and, for CO-OPS, it
  /// has at least half the datum tables; then it is written to the cache
  /// atomically. Otherwise Refreshed says why not (RefreshProblem).
  /// `current` is shared, never copied, and must not be null (a null one
  /// ends the process: qFatal). Whether a refresh is due is io::is_stale's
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
