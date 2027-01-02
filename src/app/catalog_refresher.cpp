// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/catalog_refresher.hpp"

#include <QFuture>
#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtCore/QtLogging>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <variant>

#include "mov/app/notification_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/refresh_outcome.hpp"
#include "mov/app/refresh_toasts.hpp"
#include "mov/app/stall_clock.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/fetch/progress.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/network_table.hpp"

namespace mov::app {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// P's name for a log line, NUL-terminated (the table's labels are
/// literals).
template <io::CatalogProvider P>
[[nodiscard]] const char* log_name() noexcept {
  return view::network_label<P>.data();
}

/// One log line per outcome: the background refreshes are told nowhere
/// else (Settings › Data sources reads state()).
template <io::CatalogProvider P>
void log_outcome(const RefreshOutcome& outcome) {
  const char* name = log_name<P>();
  std::visit(
      core::Overloaded{
          [&](const RefreshAccepted& a) {
            qInfo("%s station list refreshed: %llu stations (was %llu)%s", name,
                  static_cast<unsigned long long>(a.stations),
                  static_cast<unsigned long long>(a.previous),
                  a.write_error ? ", not saved" : "");
          },
          [&](const RefreshKept& k) {
            qWarning("%s station list kept: %s", name,
                     qUtf8Printable(to_message(k.problem).body));
          },
          [&](const RefreshCancelled&) {
            qInfo("%s station list refresh cancelled", name);
          },
          [&](const RefreshStalled& s) {
            qWarning("%s station list refresh stalled (%s)", name,
                     s.rule == StallRule::silent ? "silent" : "no progress");
          },
          [&](const RefreshLayerFailed&) {
            qWarning("%s station list refreshed but not shown", name);
          }},
      outcome);
}

[[nodiscard]] constexpr bool refused(RefreshStart r) noexcept {
  return r == RefreshStart::stopping or r == RefreshStart::no_catalog;
}

}  // namespace

CatalogRefresher::CatalogRefresher(providers::CatalogStore& store,
                                   StationLayers& layers,
                                   NotificationListModel& toasts,
                                   TimerSource& timers, QObject* parent)
    : QObject{parent}, store_{&store}, layers_{&layers}, toasts_{&toasts} {
  view::for_each_catalog_provider(
      [this, &timers]<class P>() { make_slot<P>(timers); });
}

CatalogRefresher::~CatalogRefresher() = default;

template <io::CatalogProvider P>
void CatalogRefresher::make_slot(TimerSource& timers) {
  Slot<P>& s = slot<P>();
  s.stall = std::make_unique<StallClock>(
      timers, stall_timeout, [this] { stop(slot<P>(), Stopping::silent); });
  s.progress =
      timers.make_timer([this] { stop(slot<P>(), Stopping::no_progress); });
  s.settle_watcher =
      std::make_unique<QFutureWatcher<providers::Refreshed<P>>>();
  QObject::connect(s.settle_watcher.get(), &QFutureWatcherBase::finished, this,
                   [this] { on_settle_finished<P>(); });
}

template <io::CatalogProvider P>
RefreshStart CatalogRefresher::refresh(RefreshTrigger trigger) {
  const RefreshStart result = start<P>(trigger);
  if (trigger == RefreshTrigger::requested) {
    slot<P>().state.last_request = result;
    if (refused(result)) {
      qInfo("%s station list: refresh not started (%s)", log_name<P>(),
            result == RefreshStart::stopping ? "the last one is stopping"
                                             : "no list is loaded");
      Q_EMIT changed();
    }
  }
  return result;
}

template <io::CatalogProvider P>
RefreshStart CatalogRefresher::start(RefreshTrigger trigger) {
  Slot<P>& s = slot<P>();
  if (s.state.running) {
    return join(s, trigger);
  }
  const SharedLayer<P>& layer = layers_->layer<P>();
  if (not layer) {
    return RefreshStart::no_catalog;
  }
  providers::CatalogRefresh<P> refreshing = store_->refresh<P>(layer->catalog);
  const std::uint64_t generation = ++s.generation;
  s.build_stop = std::move(refreshing.stop);
  s.stopping.reset();
  s.state.running = RefreshRunning{.trigger = trigger, .progress = {}};
  s.progress_watch = refreshing.progress.watch(
      *this, [this, &s, generation](fetch::Progress progress) {
        on_progress(s, generation, progress);
      });
  s.stall->start();
  s.progress->start(progress_timeout);
  watch_settle(s, refreshing.settled);
  Q_EMIT changed();
  return RefreshStart::started;
}

template <io::CatalogProvider P>
RefreshStart CatalogRefresher::join(Slot<P>& s, RefreshTrigger trigger) {
  if (s.stopping) {
    return RefreshStart::stopping;
  }
  // Called only while running.
  std::optional<RefreshRunning>& running = s.state.running;
  if (trigger == RefreshTrigger::requested and running.has_value() and
      running->trigger != RefreshTrigger::requested) {
    running->trigger = RefreshTrigger::requested;
    Q_EMIT changed();
  }
  return RefreshStart::joined;
}

template <io::CatalogProvider P>
void CatalogRefresher::watch_settle(
    Slot<P>& s, const QFuture<providers::Refreshed<P>>& settled) {
  // The watcher is idle: the previous settle was delivered before its
  // refresh could end, and a refresh starts only when none runs.
  s.settle_watcher->setFuture(settled);
}

RefreshOutcome CatalogRefresher::stopped_by(Stopping why) {
  switch (why) {
    case Stopping::silent:
      return RefreshStalled{.rule = StallRule::silent};
    case Stopping::no_progress:
      return RefreshStalled{.rule = StallRule::no_progress};
    case Stopping::cancelled:
      break;
  }
  return RefreshCancelled{};
}

template <io::CatalogProvider P>
void CatalogRefresher::on_settle_finished() {
  Slot<P>& s = slot<P>();
  QFuture<providers::Refreshed<P>> settled = s.settle_watcher->future();
  if (not s.state.running) {
    return;
  }
  stop_watching(s);
  if (settled.isCanceled()) {
    // A Network that goes cancels it too.
    finish(s, stopped_by(s.stopping.value_or(Stopping::cancelled)));
    return;
  }
  on_settled(s, providers::take_finished(settled));
}

template <io::CatalogProvider P>
void CatalogRefresher::on_settled(Slot<P>& s,
                                  providers::Refreshed<P> refreshed) {
  if (not refreshed.outcome) {
    finish(s, RefreshKept{.problem = std::move(refreshed.outcome.error())});
    return;
  }
  providers::Accepted<P> accepted = std::move(*refreshed.outcome);
  const SharedLayer<P>& current = layers_->layer<P>();
  const std::size_t previous = current ? current->catalog->size() : 0;
  const std::size_t stations = accepted.catalog->size();
  // Installing: the refresh stays under way until the layer is in, so no
  // other refresh of P starts in between.
  s.state.running->phase = RefreshPhase::installing;
  Q_EMIT changed();
  build_layer_on_pool<P>(std::move(accepted.catalog))
      .then(this, [this, generation = s.generation, previous, stations,
                   write_error = std::move(accepted.write_error)](
                      QFuture<LayerBuild<P>> built) mutable {
        Slot<P>& now = slot<P>();
        if (not is_current(now, generation)) {
          return;
        }
        LayerBuild<P> layer = providers::take_finished(built);
        if (not layer) {
          finish(now, RefreshLayerFailed{.thrown = layer.error()});
          return;
        }
        layers_->install<P>(std::move(*layer));
        finish(now, RefreshAccepted{.stations = stations,
                                    .previous = previous,
                                    .write_error = std::move(write_error)});
      });
}

template <io::CatalogProvider P>
void CatalogRefresher::on_progress(Slot<P>& s, std::uint64_t generation,
                                   fetch::Progress progress) {
  if (not is_current(s, generation) or s.stopping) {
    return;
  }
  s.stall->hear(progress);
  if (std::optional<fetch::Units>& told = s.state.running->progress;
      told != progress.units) {
    if (progress.units.done != told.value_or(fetch::Units{}).done) {
      s.progress->start(progress_timeout);
    }
    told = progress.units;
    Q_EMIT changed();
  }
}

void CatalogRefresher::refreshNow() {
  view::for_each_catalog_provider(
      [this]<class P>() { (void)refresh<P>(RefreshTrigger::requested); });
}

void CatalogRefresher::cancel() {
  view::for_each_catalog_provider(
      [this]<class P>() { stop(slot<P>(), Stopping::cancelled); });
}

template <io::CatalogProvider P>
void CatalogRefresher::stop(Slot<P>& s, Stopping why) {
  if (not s.state.running or s.stopping) {
    return;
  }
  s.stopping = why;
  stop_watching(s);
  // Stops the build unless it has finished: then the settle's value
  // arrives as usual, else its cancel.
  s.build_stop.cancel();
  Q_EMIT changed();
}

template <io::CatalogProvider P>
void CatalogRefresher::stop_watching(Slot<P>& s) {
  s.stall->stop();
  s.progress->stop();
  s.progress_watch = providers::ProgressWatch{};
}

template <io::CatalogProvider P>
void CatalogRefresher::finish(Slot<P>& s, RefreshOutcome outcome) {
  const bool requested =
      s.state.running and s.state.running->trigger == RefreshTrigger::requested;
  s.state.running.reset();
  s.stopping.reset();
  s.build_stop = providers::RefreshStop{};
  log_outcome<P>(outcome);
  if (requested) {
    if (auto toast = refresh_toast(view::network_label<P>, outcome)) {
      toasts_->post(*std::move(toast));
    }
  }
  s.state.last = std::move(outcome);
  Q_EMIT changed();
}

template <class F>
void CatalogRefresher::for_each_requested(F f) const {
  std::apply(
      [&f](const auto&... s) {
        const auto visit = [&f](const auto& one) {
          if (one.state.running and
              one.state.running->trigger == RefreshTrigger::requested) {
            f(one.stopping.has_value(), *one.state.running);
          }
        };
        (visit(s), ...);
      },
      slots_);
}

bool CatalogRefresher::refreshing() const noexcept {
  bool any = false;
  for_each_requested([&any](bool, const RefreshRunning&) { any = true; });
  return any;
}

bool CatalogRefresher::stopping() const noexcept {
  bool any = false;
  for_each_requested([&any](bool is_stopping, const RefreshRunning&) {
    any = any or is_stopping;
  });
  return any;
}

int CatalogRefresher::progressDone() const noexcept {
  int done = 0;
  for_each_requested([&done](bool, const RefreshRunning& r) {
    done += r.progress ? static_cast<int>(r.progress->done) : 0;
  });
  return done;
}

int CatalogRefresher::progressTotal() const noexcept {
  int total = 0;
  for_each_requested([&total](bool, const RefreshRunning& r) {
    total += r.progress ? static_cast<int>(r.progress->total) : 0;
  });
  return total;
}

QStringList CatalogRefresher::statusLines() const {
  QStringList lines;
  view::for_each_listed_provider([this, &lines]<class P>() {
    lines.push_back(QStringLiteral("%1: %2").arg(
        to_qstring(view::network_label<P>), refresh_status(this->state<P>())));
  });
  return lines;
}

QString refresh_status(const ProviderRefresh& state) {
  if (state.running) {
    if (state.running->phase == RefreshPhase::installing) {
      return QStringLiteral("Updating the map.");
    }
    return state.running->trigger == RefreshTrigger::requested
               ? QStringLiteral("Refreshing.")
               : QStringLiteral("Refreshing in the background.");
  }
  if (state.last_request == RefreshStart::stopping) {
    return QStringLiteral("A refresh was stopping; try again.");
  }
  if (state.last_request == RefreshStart::no_catalog) {
    return QStringLiteral("No station list is loaded yet to refresh.");
  }
  if (not state.last) {
    return QStringLiteral("Not refreshed this session.");
  }
  return std::visit(
      core::Overloaded{
          [](const RefreshAccepted& a) {
            QString line = QStringLiteral("Updated this session: %1 stations.")
                               .arg(static_cast<qulonglong>(a.stations));
            if (a.write_error) {
              line += QStringLiteral(
                  " Not saved: the next start uses the "
                  "old list.");
            }
            return line;
          },
          [](const RefreshKept& k) {
            return QStringLiteral("Not updated. ") + to_message(k.problem).body;
          },
          [](const RefreshCancelled&) {
            return QStringLiteral("The last refresh was cancelled.");
          },
          [](const RefreshStalled&) {
            return QStringLiteral(
                "Not updated: nothing new arrived, so the refresh was "
                "stopped.");
          },
          [](const RefreshLayerFailed&) {
            return QStringLiteral(
                "Updated, but shown only from the next start.");
          }},
      *state.last);
}

template RefreshStart CatalogRefresher::refresh<Coops>(RefreshTrigger);
template RefreshStart CatalogRefresher::refresh<Usgs>(RefreshTrigger);
template RefreshStart CatalogRefresher::refresh<Ndbc>(RefreshTrigger);

}  // namespace mov::app
