// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/catalog_startup.hpp"

#include <QFuture>
#include <QFutureWatcher>
#include <QObject>
#include <QtCore/QtLogging>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

#include "mov/app/catalog_refresher.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/time.hpp"
#include "mov/core/type_list.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/network_table.hpp"

namespace mov::app {

namespace {

/// The gate's waits: each catalog provider's load and the key step.
constexpr std::size_t gate_waits = core::AppNetworks::size + 1;

/// What a load left behind, in the log (Settings › Data sources shows it
/// from load_report()).
template <io::CatalogProvider P>
void log_load(const CatalogLoad& load) {
  const char* name = view::network_label<P>.data();
  if (not load) {
    qWarning("%s: no station list: %s", name,
             fetch::describe(load.error()).c_str());
    return;
  }
  if (load->cache_error) {
    qWarning(
        "%s: the cached station list did not read; the one built in is "
        "used: %s",
        name, qUtf8Printable(to_message(*load->cache_error).body));
  }
  if (load->warnings > 0) {
    qInfo("%s: the station list read with %llu warnings", name,
          static_cast<unsigned long long>(load->warnings));
  }
}

}  // namespace

LayerBuilders layers_on_pool() {
  return []<class... P>(core::TypeList<P...> /*networks*/) {
    return LayerBuilders{LayerBuilder<P>{&build_layer_on_pool<P>}...};
  }(core::AppNetworks{});
}

CatalogStartup::CatalogStartup(CatalogStartupServices services,
                               StationLayers& layers,
                               CatalogRefresher& refresher, QObject* parent)
    : QObject{parent},
      catalogs_{&services.catalogs},
      clock_{&services.clock},
      layers_{&layers},
      refresher_{&refresher},
      usgs_key_step_{std::move(services.usgs_key_step)},
      on_usgs_key_{std::move(services.on_usgs_key)},
      build_layers_{std::move(services.build_layers)} {
  // finished() comes for a value, a cancel and an exception alike: each
  // ends the step (a failed read is "no key").
  QObject::connect(&key_step_, &QFutureWatcherBase::finished, this,
                   [this] { on_key_step_ended(); });
}

CatalogStartup::~CatalogStartup() = default;

void CatalogStartup::start() {
  if (started_) {
    return;
  }
  started_ = true;
  // Counted before anything starts: an answer may come at once.
  gate_pending_ = gate_waits;
  view::for_each_catalog_provider([this]<class P>() { load_layer<P>(); });
  start_key_step();
}

template <io::CatalogProvider P>
void CatalogStartup::load_layer() {
  // The load reads on the pool; the catalog moves into a shared_ptr here
  // (no copy) and its layer is built on the pool too, as a refresh's is.
  catalogs_->load<P>().then(
      this,
      [this](QFuture<std::expected<providers::Loaded<P>, fetch::Error>> read) {
        auto load = providers::take_finished(read);
        if (not load) {
          loaded<P>(std::unexpected{std::move(load.error())});
          return;
        }
        CatalogLoadReport report{.origin = load->chosen.origin,
                                 .warnings = load->warnings.size(),
                                 .cache_error = std::move(load->cache_error)};
        std::get<LayerBuilder<P>>(build_layers_)(
            std::make_shared<const io::Catalog<P>>(
                std::move(load->chosen.catalog)))
            .then(this, [this, report = std::move(report)](
                            QFuture<LayerBuild<P>> built) mutable {
              LayerBuild<P> layer = providers::take_finished(built);
              if (not layer) {
                loaded<P>(std::unexpected{fetch::error_of(layer.error())});
                return;
              }
              layers_->install<P>(*std::move(layer));
              loaded<P>(std::move(report));
            });
      });
}

template <io::CatalogProvider P>
void CatalogStartup::loaded(CatalogLoad load) {
  log_load<P>(load);
  if (not load) {
    layers_->set_unavailable<P>();
  }
  loads_[view::network_of<P>] = std::move(load);
  gate_step_done();
}

void CatalogStartup::start_key_step() {
  key_step_.setFuture(usgs_key_step_(on_usgs_key_));
}

void CatalogStartup::on_key_step_ended() {
  if (key_step_ended_) {
    return;
  }
  key_step_ended_ = true;
  qInfo("The USGS key step has ended");
  gate_step_done();
}

void CatalogStartup::gate_step_done() {
  if (--gate_pending_ == 0) {
    go_online();
  }
}

void CatalogStartup::go_online() {
  const core::Time now = clock_->now();
  view::for_each_catalog_provider(
      [this, now]<class P>() { refresh_if_stale<P>(now); });
  ready_ = true;
  Q_EMIT ready();
}

template <io::CatalogProvider P>
void CatalogStartup::refresh_if_stale(core::Time now) {
  const SharedLayer<P>& layer = layers_->layer<P>();
  if (layer and io::is_stale(layer->catalog->header(), now)) {
    (void)refresher_->refresh<P>(RefreshTrigger::background);
  }
}

}  // namespace mov::app
