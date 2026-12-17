// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/catalog_startup.hpp"

#include <QByteArray>
#include <QFuture>
#include <QObject>
#include <QtCore/QtLogging>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "mov/app/catalog_refresher.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/station_type_list_model.hpp"
#include "mov/app/to_message.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/take_finished.hpp"

namespace mov::app {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// The pool stage's value: the layer and its report, or why there is none.
template <io::CatalogProvider P>
struct LoadedLayer {
  SharedLayer<P> layer;
  CatalogLoadReport report;
};
template <io::CatalogProvider P>
using LayerLoad = std::expected<LoadedLayer<P>, fetch::Error>;

/// The loaded catalog's layer, on a worker: the catalog moves into a
/// shared_ptr (no copy) and its layer is built.
template <io::CatalogProvider P>
[[nodiscard]] LayerLoad<P> layer_of(
    std::expected<providers::Loaded<P>, fetch::Error> loaded) noexcept {
  auto task = [&loaded]() -> LayerLoad<P> {
    if (not loaded) {
      return std::unexpected{std::move(loaded.error())};
    }
    CatalogLoadReport report{.origin = loaded->chosen.origin,
                             .warnings = loaded->warnings.size(),
                             .cache_error = std::move(loaded->cache_error)};
    LayerBuild<P> built = build_layer<P>(std::make_shared<const io::Catalog<P>>(
        std::move(loaded->chosen.catalog)));
    if (not built) {
      return std::unexpected{fetch::error_of(built.error())};
    }
    return LoadedLayer<P>{.layer = std::move(*built),
                          .report = std::move(report)};
  };
  auto on_throw = [](fetch::Thrown thrown) noexcept -> LayerLoad<P> {
    return std::unexpected{fetch::error_of(thrown)};
  };
  return fetch::guarded(task, on_throw);
}

}  // namespace

QFuture<std::optional<providers::ApiKey>> no_usgs_key() {
  return QtFuture::makeReadyValueFuture(
      std::optional<providers::ApiKey>{std::nullopt});
}

CatalogStartup::CatalogStartup(CatalogStartupServices services,
                               StationLayers& layers,
                               CatalogRefresher& refresher, QObject* parent)
    : QObject{parent},
      catalogs_{&services.catalogs},
      network_{&services.network},
      clock_{&services.clock},
      layers_{&layers},
      refresher_{&refresher},
      read_usgs_key_{std::move(services.read_usgs_key)},
      key_timer_{services.timer_source.make_timer(
          [this] { key_read(UsgsKeyStartup::timed_out, std::nullopt); })} {}

CatalogStartup::~CatalogStartup() = default;

const std::optional<CatalogLoad>& CatalogStartup::load(
    core::DataSource source) const {
  return loads_[network_index(source)];
}

void CatalogStartup::start() {
  if (started_) {
    return;
  }
  started_ = true;
  pending_ = 4;  // three layers and the key
  load_layer<Coops>();
  load_layer<Usgs>();
  load_layer<Ndbc>();
  read_key();
}

template <io::CatalogProvider P>
void CatalogStartup::load_layer() {
  // The load finishes on the pool; the layer is built in a second pool
  // stage (Launch::Async: never on the thread that attaches it, even when
  // the load has finished already), and installed on this object's thread.
  catalogs_->load<P>()
      .then(QtFuture::Launch::Async,
            [](QFuture<std::expected<providers::Loaded<P>, fetch::Error>>
                   loaded) noexcept {
              return layer_of<P>(providers::take_finished(loaded));
            })
      .then(this, [this](QFuture<LayerLoad<P>> built) {
        LayerLoad<P> load = providers::take_finished(built);
        const std::string_view token = core::to_token(P::source);
        const QByteArray name{token.data(),
                              static_cast<qsizetype>(token.size())};
        if (load) {
          const CatalogLoadReport& report = load->report;
          if (report.cache_error) {
            qWarning(
                "%s: the cached station list did not read; the one "
                "built in is used: %s",
                name.constData(),
                qUtf8Printable(to_message(*report.cache_error).body));
          }
          if (report.warnings > 0) {
            qInfo("%s: the station list read with %llu warnings",
                  name.constData(),
                  static_cast<unsigned long long>(report.warnings));
          }
          layers_->install<P>(std::move(load->layer));
          loads_[network_index(P::source)] = CatalogLoad{report};
        } else {
          qWarning("%s: no station list: %s", name.constData(),
                   fetch::describe(load.error()).c_str());
          loads_[network_index(P::source)] =
              CatalogLoad{std::unexpected{std::move(load.error())}};
        }
        step_done();
      });
}

void CatalogStartup::read_key() {
  key_timer_->start(key_bound);
  read_usgs_key_().then(
      this, [this](QFuture<std::optional<providers::ApiKey>> read) {
        std::optional<providers::ApiKey> key = providers::take_finished(read);
        const UsgsKeyStartup outcome =
            key ? UsgsKeyStartup::found : UsgsKeyStartup::none;
        key_read(outcome, std::move(key));
      });
}

void CatalogStartup::key_read(UsgsKeyStartup outcome,
                              std::optional<providers::ApiKey> key) {
  if (key_outcome_) {
    return;  // the read answered after the bound, or the bound after it
  }
  key_outcome_ = outcome;
  key_ = std::move(key);
  key_timer_->stop();
  if (outcome == UsgsKeyStartup::timed_out) {
    qWarning("The USGS API key was not read within %lld s; going on without",
             static_cast<long long>(key_bound.count()));
  }
  step_done();
}

void CatalogStartup::step_done() {
  if (--pending_ == 0) {
    finish();
  }
}

void CatalogStartup::finish() {
  network_->set_usgs_key(std::move(key_));
  key_.reset();
  const core::Time now = clock_->now();
  refresh_if_stale<Coops>(now);
  refresh_if_stale<Usgs>(now);
  refresh_if_stale<Ndbc>(now);
  settled_ = true;
  Q_EMIT settled();
}

template <io::CatalogProvider P>
void CatalogStartup::refresh_if_stale(core::Time now) {
  const SharedLayer<P>& layer = layers_->layer<P>();
  if (layer and io::is_stale(layer->catalog->header(), now)) {
    (void)refresher_->refresh<P>(RefreshTrigger::background);
  }
}

}  // namespace mov::app
