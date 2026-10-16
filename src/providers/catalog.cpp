// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/catalog.hpp"

#include <QByteArray>
#include <QFile>
#include <QFuture>
#include <QStandardPaths>
#include <QString>
#include <QtConcurrent/QtConcurrentRun>
#include <chrono>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#include "job.hpp"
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
  static cat::CoopsRequest request() { return {}; }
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
  static cat::UsgsRequest request() { return {}; }
  static std::vector<io::wire::Target> sources() {
    return {io::wire::usgs::catalog_target()};
  }
};

template <>
struct Build<Ndbc> {
  using Plan = fetch::OneStage<cat::NdbcCatalogSpec>;
  static cat::NdbcRequest request() { return {}; }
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
  return QStringLiteral(":/mov/stations/%1.json")
      .arg(QString::fromUtf8(token.data(),
                             static_cast<qsizetype>(token.size())));
}

template <io::CatalogProvider P>
[[nodiscard]] std::expected<io::Read<io::Catalog<P>>, io::Error> read_snapshot(
    core::Time now) {
  QFile file{snapshot_resource(P::source)};
  if (not file.open(QIODevice::ReadOnly)) {
    return std::unexpected{io::Error{io::FileError{
        .op = io::FileOp::open,
        .path = file.fileName().toStdString(),
        .ec = std::make_error_code(std::errc::no_such_file_or_directory)}}};
  }
  const QByteArray bytes = file.readAll();
  return io::parse_station_catalog(
             std::string_view{bytes.constData(),
                              static_cast<std::size_t>(bytes.size())},
             now, {})
      .and_then([](io::Read<io::StationCatalog> read) {
        return io::catalog_of<P>(std::move(read));
      });
}

}  // namespace

// ---- the build --------------------------------------------------------------

template <io::CatalogProvider P>
QFuture<Result<io::Catalog<P>>> CatalogProvider::fetch(FetchOptions options) {
  using B = Build<P>;
  using Plan = typename B::Plan;
  const core::Time generated =
      std::chrono::floor<std::chrono::seconds>(NetworkAccess::now(*network_));
  return detail::start_job<Plan, io::Catalog<P>>(
      *network_, B::request(), options,
      [header = header_of(B::sources(), generated)](
          Result<typename Plan::Value> r) -> Result<io::Catalog<P>> {
        if (not r) {
          return std::unexpected{std::move(r).error()};
        }
        auto catalog = io::Catalog<P>::make(header, std::move(r->value));
        if (not catalog) {
          return std::unexpected{fetch::Failure{
              .error = fetch::Error{io::FormatError{
                  .code = io::FormatErrc::duplicate_station_id,
                  .subject = std::string{catalog.error().id.value()}}},
              .unit = std::nullopt}};
        }
        return fetch::Fetched<io::Catalog<P>>{.value = *std::move(catalog),
                                              .trail = std::move(r->trail)};
      });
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

std::filesystem::path CatalogStore::cache_path(core::DataSource source) const {
  return cache_dir_ / (std::string{core::to_token(source)} + ".json");
}

template <io::CatalogProvider P>
QFuture<std::expected<Loaded<P>, io::Error>> CatalogStore::load() const {
  return QtConcurrent::run(
      [path = cache_path(P::source), now = NetworkAccess::now(*network_)]()
          -> std::expected<Loaded<P>, io::Error> {
        auto snapshot = read_snapshot<P>(now);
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
      .then(
          network_,
          [current = std::move(current), path = cache_path(P::source)](
              Result<io::Catalog<P>> r) -> QFuture<Refreshed<P>> {
            if (not r) {
              return QtFuture::makeReadyValueFuture(Refreshed<P>{
                  .catalog = std::unexpected{RefreshProblem{r.error()}},
                  .trail = {}});
            }
            fetch::Trail trail = r->trail;
            auto accepted = io::accept_refresh(current, std::move(r->value));
            if (not accepted) {
              return QtFuture::makeReadyValueFuture(Refreshed<P>{
                  .catalog = std::unexpected{RefreshProblem{accepted.error()}},
                  .trail = std::move(trail)});
            }
            return QtConcurrent::run([catalog = *std::move(accepted), path,
                                      trail =
                                          std::move(trail)]() -> Refreshed<P> {
              std::error_code ec;
              std::filesystem::create_directories(path.parent_path(), ec);
              auto written =
                  io::write_station_catalog(path, io::StationCatalog{catalog});
              if (not written) {
                return Refreshed<P>{.catalog = std::unexpected{RefreshProblem{
                                        std::move(written).error()}},
                                    .trail = trail};
              }
              return Refreshed<P>{.catalog = catalog, .trail = trail};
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
