// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/catalog.hpp"

#include <QFuture>
#include <QStandardPaths>
#include <QString>
#include <QThread>
#include <QtGlobal>
#include <expected>
#include <filesystem>
#include <memory>
#include <ranges>
#include <utility>
#include <vector>

#include "catalog_templates.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/catalog.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/wire/coops.hpp"
#include "mov/io/wire/ndbc.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/usgs.hpp"

namespace mov::providers {

namespace cat = fetch::catalog;
using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

namespace detail {

template <>
struct Build<Coops> {
  using Plan = fetch::TwoStages<cat::CoopsListsSpec, cat::CoopsBind,
                                cat::CoopsDatumsSpec>;
  /// `stations build`: every station's datums.json.
  static cat::CoopsRequest request(io::CatalogHeader header) {
    return {.header = std::move(header), .datums = cat::FullSweep{}};
  }
  /// A refresh carries the datums of `current` forward (decision 89).
  static cat::CoopsRequest refresh_request(
      io::CatalogHeader header,
      std::shared_ptr<const io::CoopsCatalog> current) {
    return {.header = std::move(header),
            .datums = cat::CarryForward{std::move(current)}};
  }
  static std::vector<io::wire::Target> sources() {
    return core::to_vector(
        io::wire::coops::every_station_list |
        std::views::transform([](io::wire::coops::StationList list) {
          return io::wire::Target{io::wire::coops::station_list_target(list)};
        }));
  }
};

template <>
struct Build<Usgs> {
  using Plan = fetch::OneStage<cat::UsgsCatalogSpec>;
  static cat::UsgsRequest request(io::CatalogHeader header) {
    return {.header = std::move(header)};
  }
  /// A refresh is a build.
  static cat::UsgsRequest refresh_request(
      io::CatalogHeader header,
      const std::shared_ptr<const io::Catalog<Usgs>>& /*current*/) {
    return request(std::move(header));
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
  /// A refresh is a build.
  static cat::NdbcRequest refresh_request(
      io::CatalogHeader header,
      const std::shared_ptr<const io::Catalog<Ndbc>>& /*current*/) {
    return request(std::move(header));
  }
  static std::vector<io::wire::Target> sources() {
    return {io::wire::ndbc::active_stations_target()};
  }
};

}  // namespace detail

template Head<Result<io::CoopsCatalog>> CatalogBuilder::fetch<Coops>(
    FetchOptions);
template Head<Result<io::UsgsCatalog>> CatalogBuilder::fetch<Usgs>(
    FetchOptions);
template Head<Result<io::NdbcCatalog>> CatalogBuilder::fetch<Ndbc>(
    FetchOptions);

// ---- the store --------------------------------------------------------------

std::filesystem::path CatalogStore::default_cache_dir() {
  const QString root =
      QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  return std::filesystem::path{root.toStdU16String()} / "stations";
}

void RefreshStop::cancel() {
  if (not build_) {
    return;
  }
  if (QThread::currentThread() != thread_) {
    qFatal("RefreshStop::cancel: on another thread than the Network's");
  }
  // The build finishes on this thread, so it cannot finish in between.
  if (not build_->isFinished()) {
    build_->cancel();
  }
  build_.reset();
}

template QFuture<std::expected<Loaded<Coops>, fetch::Error>>
CatalogStore::load<Coops>() const;
template QFuture<std::expected<Loaded<Usgs>, fetch::Error>>
CatalogStore::load<Usgs>() const;
template QFuture<std::expected<Loaded<Ndbc>, fetch::Error>>
CatalogStore::load<Ndbc>() const;
template CatalogRefresh<Coops> CatalogStore::refresh<Coops>(
    std::shared_ptr<const io::CoopsCatalog>);
template CatalogRefresh<Usgs> CatalogStore::refresh<Usgs>(
    std::shared_ptr<const io::UsgsCatalog>);
template CatalogRefresh<Ndbc> CatalogStore::refresh<Ndbc>(
    std::shared_ptr<const io::NdbcCatalog>);

}  // namespace mov::providers
