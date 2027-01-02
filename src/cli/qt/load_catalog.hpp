// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <QFuture>
#include <QObject>
#include <QThreadPool>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mov/cli/describe.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/take_finished.hpp"
#include "session.hpp"

namespace mov::cli::qt::detail {

/// `file` when given (--catalog), else the store's (the snapshot compiled
/// in, or the newer cache). Read on the pool; the future is consumed with
/// then(receiver, ...).
template <io::CatalogProvider P>
[[nodiscard]] QFuture<CatalogLoad<P>> load_catalog(
    QObject* receiver, const RunContext& context,
    const std::optional<std::filesystem::path>& file) {
  const core::Time now = clock_of(*context.config);
  if (file) {
    return providers::run_guarded(
        *QThreadPool::globalInstance(),
        [file = *file, now,
         stop = context.config->interrupted]() -> CatalogLoad<P> {
          auto read =
              io::read_station_catalog(file, now, io::ReadContext{.stop = stop})
                  .and_then([](io::Read<io::StationCatalog> r) {
                    return io::catalog_of<P>(std::move(r));
                  });
          if (not read) {
            return std::unexpected{describe(read.error(), file)};
          }
          return CatalogInUse<P>{
              .catalog = std::move(read->value),
              .name = std::format("the catalog {}", printable_path(file)),
              .warnings = described(read->warnings, file)};
        },
        diagnosed([](Diagnostic d) -> CatalogLoad<P> {
          return std::unexpected{std::move(d)};
        }));
  }
  const providers::CatalogStore store{*context.network,
                                      context.config->cache_dir};
  return store.load<P>().then(
      receiver,
      [path = store.cache_path<P>()](
          QFuture<std::expected<providers::Loaded<P>, fetch::Error>> f)
          -> CatalogLoad<P> {
        auto loaded = providers::take_finished(f);
        if (not loaded) {
          // An io error reading the snapshot, or a read that threw.
          const std::optional<io::Error> io_error =
              fetch::as_io(loaded.error());
          return std::unexpected{
              io_error
                  ? describe(*io_error, path)
                  : thrown_diagnostic(fetch::thrown_of(loaded.error())
                                          .value_or(fetch::Thrown::other))};
        }
        std::vector<Diagnostic> warnings = described(loaded->warnings, path);
        if (loaded->cache_error) {
          Diagnostic d = describe(*loaded->cache_error, path);
          d.severity = Severity::warning;
          warnings.push_back(std::move(d));
        }
        const bool snapshot =
            loaded->chosen.origin == io::CatalogOrigin::snapshot;
        std::string name =
            std::format("the {} station catalog (generated {})",
                        snapshot ? "compiled-in" : "cached",
                        generated(loaded->chosen.catalog.header()));
        return CatalogInUse<P>{.catalog = std::move(loaded->chosen.catalog),
                               .name = std::move(name),
                               .warnings = std::move(warnings)};
      });
}

}  // namespace mov::cli::qt::detail
