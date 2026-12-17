// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/catalog_refresher.hpp"

#include <QByteArray>
#include <QFuture>
#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QtCore/QtLogging>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/station_type_list_model.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/network_rows.hpp"

namespace mov::app {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

[[nodiscard]] QString name_of(core::DataSource source) {
  const std::string_view name =
      view::label(view::NetworkRow{.source = source, .type = std::nullopt});
  return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

[[nodiscard]] QString not_updated(core::DataSource source) {
  return QStringLiteral("The %1 station list was not updated")
      .arg(name_of(source));
}

/// The toast a requested refresh ends in; none for a cancel.
[[nodiscard]] std::optional<Toast> toast_of(core::DataSource source,
                                            const RefreshOutcome& outcome) {
  const auto toast = [](Toast::Kind kind, Message message) {
    return std::optional<Toast>{Toast{
        .kind = kind, .message = std::move(message), .origin = std::nullopt}};
  };
  return std::visit(
      core::Overloaded{
          [&](const RefreshAccepted& a) {
            Message m{.title = QStringLiteral("The %1 station list was updated")
                                   .arg(name_of(source)),
                      .body = QStringLiteral("It has %1 stations; it had %2.")
                                  .arg(static_cast<qulonglong>(a.stations))
                                  .arg(static_cast<qulonglong>(a.previous)),
                      .details = {}};
            if (not a.write_error) {
              return toast(Toast::Kind::success, std::move(m));
            }
            const Message why = to_message(*a.write_error);
            m.body += QStringLiteral(
                " It could not be saved, so the next start uses the old "
                "list.");
            m.details = why.body;
            return toast(Toast::Kind::warning, std::move(m));
          },
          [&](const RefreshKept& k) {
            Message m = to_message(k.problem);
            m.title = not_updated(source);
            return toast(Toast::Kind::warning, std::move(m));
          },
          [](const RefreshCancelled&) { return std::optional<Toast>{}; },
          [&](const RefreshStalled&) {
            return toast(
                Toast::Kind::warning,
                Message{.title = not_updated(source),
                        .body = QStringLiteral(
                            "No request finished for two minutes, so the "
                            "refresh was stopped. Try again later."),
                        .details = {}});
          },
          [&](const RefreshLayerFailed& f) {
            return toast(
                Toast::Kind::error,
                Message{
                    .title = not_updated(source),
                    .body = QStringLiteral(
                                "The new list was saved but could not be shown "
                                "(%1). It is used from the next start.")
                                .arg(f.thrown == fetch::Thrown::out_of_memory
                                         ? QStringLiteral("out of memory")
                                         : QStringLiteral("an internal "
                                                          "error")),
                    .details = {}});
          }},
      outcome);
}

/// One log line per outcome: the background refreshes are told nowhere
/// else (Settings › Data sources reads state()).
void log_outcome(core::DataSource source, const RefreshOutcome& outcome) {
  const QByteArray name = name_of(source).toUtf8();
  std::visit(
      core::Overloaded{
          [&](const RefreshAccepted& a) {
            qInfo("%s station list refreshed: %llu stations (was %llu)%s",
                  name.constData(), static_cast<unsigned long long>(a.stations),
                  static_cast<unsigned long long>(a.previous),
                  a.write_error ? ", not saved" : "");
          },
          [&](const RefreshKept& k) {
            qWarning("%s station list kept: %s", name.constData(),
                     qUtf8Printable(to_message(k.problem).body));
          },
          [&](const RefreshCancelled&) {
            qInfo("%s station list refresh cancelled", name.constData());
          },
          [&](const RefreshStalled&) {
            qWarning("%s station list refresh stalled", name.constData());
          },
          [&](const RefreshLayerFailed&) {
            qWarning("%s station list refreshed but not shown",
                     name.constData());
          }},
      outcome);
}

}  // namespace

CatalogRefresher::CatalogRefresher(providers::CatalogStore& store,
                                   StationLayers& layers,
                                   NotificationListModel& toasts,
                                   TimerSource& timers, QObject* parent)
    : QObject{parent},
      store_{&store},
      layers_{&layers},
      toasts_{&toasts},
      slots_{[&] {
        std::array<Slot, view::network_table.size()> made;
        for (std::size_t i = 0; i < made.size(); ++i) {
          Slot& s = made[i];
          s.source = view::network_table[i].source;
          s.stall = timers.make_timer(
              [this, i] { stop(slots_[i], Stopping::stalled); });
        }
        return made;
      }()} {}

CatalogRefresher::~CatalogRefresher() = default;

CatalogRefresher::Slot& CatalogRefresher::slot(core::DataSource source) {
  return slots_[network_index(source)];
}

const ProviderRefresh& CatalogRefresher::state(core::DataSource source) const {
  return slots_[network_index(source)].state;
}

template <io::CatalogProvider P>
bool CatalogRefresher::refresh(RefreshTrigger trigger) {
  Slot& s = slot(P::source);
  if (s.state.running) {
    if (s.stopping) {
      return false;
    }
    if (trigger == RefreshTrigger::requested and
        not s.state.running->requested) {
      s.state.running->requested = true;
      Q_EMIT changed();
    }
    return true;
  }
  const SharedLayer<P>& layer = layers_->layer<P>();
  if (not layer) {
    return false;
  }
  providers::CatalogRefresh<P> refreshing = store_->refresh<P>(layer->catalog);
  const std::uint64_t generation = ++s.generation;
  s.stop = std::move(refreshing.stop);
  s.stopping.reset();
  s.state.running = RefreshRunning{
      .requested = trigger == RefreshTrigger::requested, .progress = {}};
  s.watch = refreshing.progress.watch(
      *this, [this, &s, generation](fetch::Progress progress) {
        on_progress(s, generation, progress);
      });
  s.stall->start(stall_timeout);
  auto settle = std::make_unique<QFutureWatcher<providers::Refreshed<P>>>();
  QObject::connect(
      settle.get(), &QFutureWatcherBase::finished, this,
      [this, watcher = settle.get(), generation] {
        QFuture<providers::Refreshed<P>> settled = watcher->future();
        if (settled.isCanceled()) {
          on_canceled(slot(P::source), generation);
        } else {
          on_settled<P>(generation, providers::take_finished(settled));
        }
      });
  settle->setFuture(std::move(refreshing.settled));
  // The previous watcher may be the one whose finished() is being emitted
  // (a refresh started from a handler of changed()): deleted later.
  if (s.settle) {
    s.settle.release()->deleteLater();
  }
  s.settle = std::move(settle);
  Q_EMIT changed();
  return true;
}

void CatalogRefresher::refreshNow() {
  (void)refresh<Coops>(RefreshTrigger::requested);
  (void)refresh<Usgs>(RefreshTrigger::requested);
  (void)refresh<Ndbc>(RefreshTrigger::requested);
}

void CatalogRefresher::cancel() {
  for (Slot& s : slots_) {
    if (s.state.running and not s.stopping) {
      stop(s, Stopping::cancelled);
    }
  }
}

void CatalogRefresher::stop(Slot& s, Stopping why) {
  if (not s.state.running or s.stopping) {
    return;
  }
  s.stopping = why;
  s.stall->stop();
  s.watch = providers::ProgressWatch{};
  // Stops the build unless it has finished: then the settle's outcome
  // arrives as usual, else on_canceled.
  s.stop.cancel();
  Q_EMIT changed();
}

void CatalogRefresher::on_progress(Slot& s, std::uint64_t generation,
                                   fetch::Progress progress) {
  if (generation != s.generation or not s.state.running or s.stopping) {
    return;
  }
  s.state.running->progress = progress;
  s.stall->start(stall_timeout);
  Q_EMIT changed();
}

template <io::CatalogProvider P>
void CatalogRefresher::on_settled(std::uint64_t generation,
                                  providers::Refreshed<P> refreshed) {
  Slot& s = slot(P::source);
  if (generation != s.generation or not s.state.running) {
    return;
  }
  s.stall->stop();
  s.watch = providers::ProgressWatch{};
  if (not refreshed.outcome) {
    finish(s, RefreshKept{.problem = std::move(refreshed.outcome.error())});
    return;
  }
  providers::Accepted<P> accepted = std::move(*refreshed.outcome);
  const SharedLayer<P>& current = layers_->layer<P>();
  const std::size_t previous = current ? current->catalog->size() : 0;
  const std::size_t stations = accepted.catalog->size();
  // The layer is built on the pool; the refresh stays under way until it
  // is installed, so no other refresh of P starts in between.
  build_layer_on_pool<P>(std::move(accepted.catalog))
      .then(this, [this, generation, previous, stations,
                   write_error = std::move(accepted.write_error)](
                      QFuture<LayerBuild<P>> built) mutable {
        Slot& slot_now = slot(P::source);
        if (generation != slot_now.generation) {
          return;
        }
        LayerBuild<P> layer = providers::take_finished(built);
        if (not layer) {
          finish(slot_now, RefreshLayerFailed{.thrown = layer.error()});
          return;
        }
        layers_->install<P>(std::move(*layer));
        finish(slot_now,
               RefreshAccepted{.stations = stations,
                               .previous = previous,
                               .write_error = std::move(write_error)});
      });
}

void CatalogRefresher::on_canceled(Slot& s, std::uint64_t generation) {
  if (generation != s.generation or not s.state.running) {
    return;
  }
  s.stall->stop();
  s.watch = providers::ProgressWatch{};
  finish(s, s.stopping == Stopping::stalled
                ? RefreshOutcome{RefreshStalled{}}
                : RefreshOutcome{RefreshCancelled{}});
}

void CatalogRefresher::finish(Slot& s, RefreshOutcome outcome) {
  const bool requested = s.state.running and s.state.running->requested;
  s.state.running.reset();
  s.stopping.reset();
  s.stop = providers::RefreshStop{};
  log_outcome(s.source, outcome);
  if (requested) {
    if (auto toast = toast_of(s.source, outcome)) {
      toasts_->post(*std::move(toast));
    }
  }
  s.state.last = std::move(outcome);
  Q_EMIT changed();
}

bool CatalogRefresher::refreshing() const noexcept {
  return std::ranges::any_of(
      slots_, [](const Slot& s) { return s.state.running.has_value(); });
}

int CatalogRefresher::progressDone() const noexcept {
  int done = 0;
  for (const Slot& s : slots_) {
    if (s.state.running and s.state.running->progress) {
      done += static_cast<int>(s.state.running->progress->done);
    }
  }
  return done;
}

int CatalogRefresher::progressTotal() const noexcept {
  int total = 0;
  for (const Slot& s : slots_) {
    if (s.state.running and s.state.running->progress) {
      total += static_cast<int>(s.state.running->progress->total);
    }
  }
  return total;
}

template bool CatalogRefresher::refresh<Coops>(RefreshTrigger);
template bool CatalogRefresher::refresh<Usgs>(RefreshTrigger);
template bool CatalogRefresher::refresh<Ndbc>(RefreshTrigger);

}  // namespace mov::app
