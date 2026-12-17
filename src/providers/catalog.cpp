// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/catalog.hpp"

#include <QByteArray>
#include <QFile>
#include <QFuture>
#include <QStandardPaths>
#include <QString>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>
#include <QtGlobal>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <ranges>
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
#include "mov/core/to_vector.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/catalog.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/wire/coops.hpp"
#include "mov/io/wire/ndbc.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/usgs.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/detail/job.hpp"
#include "mov/providers/take_finished.hpp"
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
  // A lost datums.json kept its station's table (decision 89): only a lost
  // list makes the build incomplete.
  auto failed = fetch::lost_units(trail);
  std::erase_if(failed, [](const fetch::UnitLabel& unit) {
    return std::holds_alternative<fetch::DatumsPart>(unit);
  });
  if (not failed.empty()) {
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
    const std::filesystem::path& path, const io::Catalog<P>& catalog);

/// What a build makes of the store's refresh; on the pool (the checks and
/// the write are O(stations), and so is making the accepted catalog shared).
template <io::CatalogProvider P>
[[nodiscard]] Refreshed<P> settle(const io::Catalog<P>& current,
                                  Result<io::Catalog<P>> r,
                                  const std::filesystem::path& path) {
  if (not r) {
    return Refreshed<P>{
        .outcome = std::unexpected{RefreshProblem{std::move(r).error()}},
        .trail = {}};
  }
  auto accepted = acceptable(current, std::move(r->value), r->trail);
  if (not accepted) {
    return Refreshed<P>{.outcome = std::unexpected{std::move(accepted).error()},
                        .trail = std::move(r->trail)};
  }
  std::optional<io::Error> write_error = write_cache(path, *accepted);
  return Refreshed<P>{
      .outcome = Accepted<P>{.catalog = std::make_shared<const io::Catalog<P>>(
                                 *std::move(accepted)),
                             .write_error = std::move(write_error)},
      .trail = std::move(r->trail)};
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

namespace {

/// The build of `request(header)`, its header made now (whole seconds).
template <io::CatalogProvider P, class MakeRequest>
[[nodiscard]] Head<Result<io::Catalog<P>>> start_build(Network& network,
                                                       FetchOptions options,
                                                       MakeRequest request) {
  using B = Build<P>;
  const core::Time generated =
      std::chrono::floor<std::chrono::seconds>(NetworkAccess::now(network));
  return detail::start_job<typename B::Plan, io::Catalog<P>>(
      network, request(header_of(B::sources(), generated)), options,
      [](io::Catalog<P>&& catalog) { return std::move(catalog); });
}

}  // namespace

template <io::CatalogProvider P>
Head<Result<io::Catalog<P>>> CatalogBuilder::fetch(FetchOptions options) {
  return start_build<P>(*network_, options, [](io::CatalogHeader header) {
    return Build<P>::request(std::move(header));
  });
}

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

template <io::CatalogProvider P>
QFuture<std::expected<Loaded<P>, fetch::Error>> CatalogStore::load() const {
  detail::assert_on_network_thread(*network_);
  return QtConcurrent::run([path = cache_path<P>(),
                            now = NetworkAccess::now(*network_)]() noexcept {
    // guarded: an exception (out of memory decompressing, say) is a value,
    // so the consumer's continuation always runs.
    return detail::guarded_fetch<Loaded<P>>(
        [&]() -> std::expected<Loaded<P>, fetch::Error> {
          auto snapshot = read_snapshot<P>();
          if (not snapshot) {
            return std::unexpected{fetch::lift_io(std::move(snapshot).error())};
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
  });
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

template <io::CatalogProvider P>
CatalogRefresh<P> CatalogStore::refresh(
    std::shared_ptr<const io::Catalog<P>> current) {
  if (not current) {
    qFatal("CatalogStore::refresh: no current catalog");
  }
  Head<Result<io::Catalog<P>>> head = start_build<P>(
      *network_, catalog_options(), [&current](io::CatalogHeader header) {
        return Build<P>::refresh_request(std::move(header), current);
      });
  ProgressView progress = head.progress();
  QFuture<Result<io::Catalog<P>>> build =
      detail::HeadAccess::future(std::move(head));
  // The settle is a pool task after the build, not a stage that a cancel
  // crosses: the owner cancels the build only (RefreshStop; gui-design.md
  // §3.4, rule 2). The build's result goes straight to the pool: nothing of
  // it is looked at, or copied, on the Network's thread.
  QFuture<Refreshed<P>> settled = build.then(
      QtFuture::Launch::Async,
      [current = std::move(current), path = cache_path<P>()](
          QFuture<Result<io::Catalog<P>>> built) noexcept -> Refreshed<P> {
        auto task = [&] {
          return settle(*current, providers::take_finished(built), path);
        };
        // A throw is a failed refresh, never a future that holds an
        // exception; the value it becomes allocates nothing.
        auto on_throw = [](fetch::Thrown thrown) noexcept {
          return Refreshed<P>{
              .outcome = std::unexpected{RefreshProblem{fetch::Failure{
                  .error = fetch::error_of(thrown), .unit = std::nullopt}}},
              .trail = {}};
        };
        return fetch::guarded(task, on_throw);
      });
  return CatalogRefresh<P>{
      .stop = RefreshStop{QFuture<void>{build}, network_->thread()},
      .progress = std::move(progress),
      .settled = std::move(settled)};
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
