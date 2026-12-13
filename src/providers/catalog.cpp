// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/catalog.hpp"

#include <QByteArray>
#include <QFile>
#include <QFuture>
#include <QStandardPaths>
#include <QString>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/catalog.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/wire/coops.hpp"
#include "mov/io/wire/ndbc.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/usgs.hpp"
#include "mov/providers/detail/job.hpp"
#include "mov/providers/url.hpp"

namespace mov::providers {

namespace {

namespace cat = fetch::catalog;
using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;
using detail::NetworkAccess;

/// What a provider's catalog build runs and asks.
template <class P>
struct Build;

template <>
struct Build<Coops> {
  using Plan = fetch::TwoStages<cat::CoopsListsSpec, cat::CoopsBind,
                                cat::CoopsDatumsSpec>;
  static cat::CoopsRequest request(io::CatalogHeader header) {
    return {.header = std::move(header)};
  }
  static std::vector<io::wire::Target> sources() {
    std::vector<io::wire::Target> out;
    out.reserve(io::wire::coops::every_station_list.size());
    for (const auto list : io::wire::coops::every_station_list) {
      out.emplace_back(io::wire::coops::station_list_target(list));
    }
    return out;
  }
};

template <>
struct Build<Usgs> {
  using Plan = fetch::OneStage<cat::UsgsCatalogSpec>;
  static cat::UsgsRequest request(io::CatalogHeader header) {
    return {.header = std::move(header)};
  }
  static std::vector<io::wire::Target> sources() {
    return {io::wire::usgs::catalog_target()};
  }
};

template <>
struct Build<Ndbc> {
  using Plan = fetch::OneStage<cat::NdbcCatalogSpec>;
  static cat::NdbcRequest request(io::CatalogHeader header) {
    return {.header = std::move(header)};
  }
  static std::vector<io::wire::Target> sources() {
    return {io::wire::ndbc::active_stations_target()};
  }
};

[[nodiscard]] io::CatalogHeader header_of(
    const std::vector<io::wire::Target>& targets, core::Time generated) {
  io::CatalogHeader header{.generated = generated, .sources = {}};
  for (const auto& target : targets) {
    const QByteArray url = to_qurl(target).toEncoded();
    auto text = core::StationText::make(url.toStdString());
    if (text) {
      header.sources.push_back(
          io::CatalogSource{.url = *std::move(text), .retrieved = generated});
    }
  }
  return header;
}

/// The catalog's resource in the program.
[[nodiscard]] QString snapshot_resource(core::DataSource source) {
  const std::string_view token = core::to_token(source);
  return QStringLiteral(":/mov/stations/%1.json.gz")
      .arg(QString::fromUtf8(token.data(),
                             static_cast<qsizetype>(token.size())));
}

/// The compiled-in snapshot, inflated and read without the clock check
/// (io::parse_station_snapshot, decision 44).
template <io::CatalogProvider P>
[[nodiscard]] std::expected<io::Read<io::Catalog<P>>, io::Error>
read_snapshot() {
  QFile file{snapshot_resource(P::source)};
  if (not file.open(QIODevice::ReadOnly)) {
    return std::unexpected{io::Error{io::FileError{
        .op = io::FileOp::open,
        .path = file.fileName().toStdString(),
        .ec = std::make_error_code(std::errc::no_such_file_or_directory)}}};
  }
  const QByteArray bytes = file.readAll();
  return io::parse_station_snapshot(
             std::as_bytes(std::span{bytes.constData(),
                                     static_cast<std::size_t>(bytes.size())}),
             {})
      .and_then([](io::Read<io::StationCatalog> read) {
        return io::catalog_of<P>(std::move(read));
      });
}

/// The units a lenient build lost (UnitFailed, ChainStopped).
[[nodiscard]] std::vector<fetch::UnitLabel> failed_units(
    const fetch::Trail& trail) {
  std::vector<fetch::UnitLabel> out;
  for (const fetch::Warning& w : trail.warnings) {
    const auto* f = std::get_if<fetch::FetchWarning>(&w);
    if (f == nullptr) {
      continue;
    }
    if (const auto* failed = std::get_if<fetch::UnitFailed>(f)) {
      out.push_back(failed->unit);
    } else if (const auto* stopped = std::get_if<fetch::ChainStopped>(f)) {
      out.push_back(stopped->unit);
    }
  }
  return out;
}

/// The CO-OPS stations with a datum table.
[[nodiscard]] std::size_t datum_tables(const io::CoopsCatalog& catalog) {
  return static_cast<std::size_t>(std::ranges::count_if(
      catalog.entries(),
      [](const auto& entry) { return entry.caps.datums.has_value(); }));
}

/// The refreshed catalog when it may replace `current`: complete, accepted
/// by io::accept_refresh, and (CO-OPS) with at least half the datum tables,
/// rounded up, as accept_refresh's station rule.
template <io::CatalogProvider P>
[[nodiscard]] std::expected<io::Catalog<P>, RefreshProblem> acceptable(
    const io::Catalog<P>& current, io::Catalog<P> refreshed,
    const fetch::Trail& trail) {
  if (auto failed = failed_units(trail); not failed.empty()) {
    return std::unexpected{Incomplete{.failed_units = std::move(failed)}};
  }
  if constexpr (std::is_same_v<P, Coops>) {
    const std::size_t had = datum_tables(current);
    const std::size_t has = datum_tables(refreshed);
    if (has < (had + 1) / 2) {
      return std::unexpected{
          TooFewDatumTables{.current = had, .refreshed = has}};
    }
  }
  auto accepted = io::accept_refresh(current, std::move(refreshed));
  if (not accepted) {
    return std::unexpected{RefreshProblem{std::move(accepted).error()}};
  }
  return *std::move(accepted);
}

/// Writes the catalog to the cache; the error, if it failed.
template <io::CatalogProvider P>
[[nodiscard]] std::optional<io::Error> write_cache(
    const std::filesystem::path& path, const io::Catalog<P>& catalog) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  auto written = io::write_station_catalog(path, io::StationCatalog{catalog});
  if (not written) {
    return std::move(written).error();
  }
  return std::nullopt;
}

}  // namespace

// ---- the build --------------------------------------------------------------

template <io::CatalogProvider P>
QFuture<Result<io::Catalog<P>>> CatalogProvider::fetch(FetchOptions options) {
  using B = Build<P>;
  const core::Time generated =
      std::chrono::floor<std::chrono::seconds>(NetworkAccess::now(*network_));
  return detail::start_job<typename B::Plan, io::Catalog<P>>(
      *network_, B::request(header_of(B::sources(), generated)), options,
      [](io::Catalog<P>&& catalog) { return std::move(catalog); });
}

template QFuture<Result<io::CoopsCatalog>> CatalogProvider::fetch<Coops>(
    FetchOptions);
template QFuture<Result<io::UsgsCatalog>> CatalogProvider::fetch<Usgs>(
    FetchOptions);
template QFuture<Result<io::NdbcCatalog>> CatalogProvider::fetch<Ndbc>(
    FetchOptions);

// ---- the store --------------------------------------------------------------

std::filesystem::path CatalogStore::default_cache_dir() {
  const QString root =
      QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  return std::filesystem::path{root.toStdU16String()} / "stations";
}

template <io::CatalogProvider P>
QFuture<std::expected<Loaded<P>, io::Error>> CatalogStore::load() const {
  detail::assert_on_network_thread(*network_);
  return QtConcurrent::run(
      [path = cache_path<P>(), now = NetworkAccess::now(*network_)]()
          -> std::expected<Loaded<P>, io::Error> {
        auto snapshot = read_snapshot<P>();
        if (not snapshot) {
          return std::unexpected{std::move(snapshot).error()};
        }
        std::optional<io::Catalog<P>> cache;
        std::optional<io::Error> cache_error;
        std::vector<io::Warning> cache_warnings;
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
          auto read = io::read_station_catalog(path, now, {})
                          .and_then([](io::Read<io::StationCatalog> r) {
                            return io::catalog_of<P>(std::move(r));
                          });
          if (read) {
            cache = std::move(read->value);
            cache_warnings = std::move(read->warnings);
          } else {
            cache_error = std::move(read).error();
          }
        }
        io::Chosen<P> chosen =
            io::choose_catalog(std::move(snapshot->value), std::move(cache));
        std::vector<io::Warning> warnings =
            chosen.origin == io::CatalogOrigin::cache
                ? std::move(cache_warnings)
                : std::move(snapshot->warnings);
        return Loaded<P>{.chosen = std::move(chosen),
                         .warnings = std::move(warnings),
                         .cache_error = std::move(cache_error)};
      });
}

template <io::CatalogProvider P>
QFuture<Refreshed<P>> CatalogStore::refresh(io::Catalog<P> current) {
  return CatalogProvider{*network_}
      .fetch<P>()
      .then(network_,
            [current = std::move(current), path = cache_path<P>()](
                Result<io::Catalog<P>> r) mutable -> QFuture<Refreshed<P>> {
              if (not r) {
                return QtFuture::makeReadyValueFuture(Refreshed<P>{
                    .catalog =
                        std::unexpected{RefreshProblem{std::move(r).error()}},
                    .write_error = std::nullopt,
                    .trail = {}});
              }
              auto accepted =
                  acceptable(current, std::move(r->value), r->trail);
              if (not accepted) {
                return QtFuture::makeReadyValueFuture(Refreshed<P>{
                    .catalog = std::unexpected{std::move(accepted).error()},
                    .write_error = std::nullopt,
                    .trail = std::move(r->trail)});
              }
              return QtConcurrent::run(
                  [catalog = *std::move(accepted), path = std::move(path),
                   trail = std::move(r->trail)]() mutable -> Refreshed<P> {
                    std::optional<io::Error> write_error =
                        write_cache(path, catalog);
                    return Refreshed<P>{.catalog = std::move(catalog),
                                        .write_error = std::move(write_error),
                                        .trail = std::move(trail)};
                  });
            })
      .unwrap();
}

template QFuture<std::expected<Loaded<Coops>, io::Error>>
CatalogStore::load<Coops>() const;
template QFuture<std::expected<Loaded<Usgs>, io::Error>>
CatalogStore::load<Usgs>() const;
template QFuture<std::expected<Loaded<Ndbc>, io::Error>>
CatalogStore::load<Ndbc>() const;
template QFuture<Refreshed<Coops>> CatalogStore::refresh<Coops>(
    io::CoopsCatalog);
template QFuture<Refreshed<Usgs>> CatalogStore::refresh<Usgs>(io::UsgsCatalog);
template QFuture<Refreshed<Ndbc>> CatalogStore::refresh<Ndbc>(io::NdbcCatalog);

}  // namespace mov::providers
