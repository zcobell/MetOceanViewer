// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <cstdint>
#include <expected>
#include <functional>

namespace mov::app {

/// The map's tile cache as the map plugin opens it: its
/// `maplibre.cache.directory` and `maplibre.cache.size`
/// (MapSettings::tileCacheDirectory, tileCacheSize).
struct TileCacheLocation {
  QString directory;
  std::uint64_t bytes = 0;
};

/// Why a Clear did not empty the cache: the map library's reason, for the
/// log and the hint.
struct TileCacheClearFailure {
  QString reason;
};

/// Empties the map's tile cache while the map runs (decision 103). ui
/// implements it over MapLibre's database file source, the one the map
/// uses; app sees only this seam, so no MapLibre header reaches app.
class TileCacheClearer {
 public:
  using Done = std::function<void(std::expected<void, TileCacheClearFailure>)>;

  TileCacheClearer() = default;
  TileCacheClearer(const TileCacheClearer&) = delete;
  TileCacheClearer& operator=(const TileCacheClearer&) = delete;
  TileCacheClearer(TileCacheClearer&&) = delete;
  TileCacheClearer& operator=(TileCacheClearer&&) = delete;
  virtual ~TileCacheClearer() = default;

  /// Starts emptying the cache at `cache`, off the GUI thread; `done` is
  /// called once on the GUI thread with the outcome, unless the clearer is
  /// destroyed first.
  virtual void clear(const TileCacheLocation& cache, Done done) = 0;
};

}  // namespace mov::app
