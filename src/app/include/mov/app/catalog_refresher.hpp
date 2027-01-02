// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QStringList>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <tuple>

#include "mov/app/notification_list_model.hpp"
#include "mov/app/refresh_outcome.hpp"
#include "mov/app/stall_clock.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/station.hpp"
#include "mov/core/type_list.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/progress.hpp"
#include "mov/view/network_table.hpp"

namespace mov::app {

/// What CatalogRefresher::refresh() did.
enum class RefreshStart : std::uint8_t {
  started,     ///< a refresh is under way
  joined,      ///< one was under way already; this joins it
  stopping,    ///< refused: the provider's refresh is stopping
  no_catalog,  ///< refused: no layer is installed to refresh from
};

/// Where a refresh under way is.
enum class RefreshPhase : std::uint8_t {
  building,    ///< the catalog is fetched and decided on
  installing,  ///< accepted: its layer builds on the pool
};

/// A refresh under way.
struct RefreshRunning {
  /// requested once the user asked for it, or for its provider while it
  /// ran; background until then.
  RefreshTrigger trigger;
  /// The build's last progress, "3 of 9 requests"; nullopt before its
  /// first.
  std::optional<fetch::Units> progress;
  RefreshPhase phase = RefreshPhase::building;
};

/// One provider's refresh: under way or not, how the last one ended, and
/// what the user's last request for it did.
struct ProviderRefresh {
  std::optional<RefreshRunning> running;
  std::optional<RefreshOutcome> last;
  /// What the last requested refresh() (refreshNow()) did: a refusal stays
  /// here for Settings › Data sources until the next request.
  std::optional<RefreshStart> last_request;
};

/// One provider's refresh as Settings › Data sources tells it, one plain
/// sentence: under way, how the last one this session ended, a refused
/// request, or "Not refreshed this session".
[[nodiscard]] QString refresh_status(const ProviderRefresh& state);

/// Refreshes the station catalogs (docs/gui-design.md §4.5): one refresh
/// per provider at a time, from the catalog StationLayers has installed;
/// an accepted catalog is built into a layer on the pool and installed.
/// Separate from CatalogStartup, which runs once: refreshes run all
/// session, at the startup's call and the user's.
///
/// - **Background** refreshes (the startup's, for a stale catalog) are
///   silent: their outcome is state() and the log, and the properties
///   below do not count them.
/// - **Requested** ones (Settings › Data sources, refreshNow()) show their
///   progress (refreshing, progressDone, progressTotal) and end in a toast
///   (refresh_toast), except a cancel, which the user made.
/// - **A request while one runs** joins it: the running refresh becomes a
///   requested one, and no second starts. A request while one is stopping
///   (cancelled or stalled, its settle not yet in) is refused.
/// - **Stall:** a refresh without a sign of life for stall_timeout is stopped
///   and ends RefreshStalled, by the rule of every fetch (StallClock): behind
///   other requests to a host that answers them it waits its turn. One whose
///   requests done do not grow for progress_timeout ends RefreshStalled too,
///   whatever it waits for.
/// - **Cancel** stops the build (RefreshStop): the refresh then ends
///   RefreshCancelled. A build that had finished is not stopped: its
///   settle runs on, writes the cache, and its outcome arrives as usual,
///   accepted ones installed.
///
/// Progress is watched on the Network's thread, which is this object's
/// (the GUI thread); the watch is dropped when the refresh stops or
/// settles, so no progress is heard after either. Nothing here is a kept
/// chain: the settle is a pool future, never cancelled, observed by a
/// QFutureWatcher this object owns (its value or its cancel), never by
/// then(this).onCanceled(this) (§3.4 rule 3).
///
/// Registered for QML by ui as the uncreatable type `CatalogRefresher`.
/// Not final: QML's registration derives from it.
class CatalogRefresher : public QObject {
  Q_OBJECT
  /// A requested refresh is under way.
  Q_PROPERTY(bool refreshing READ refreshing NOTIFY changed FINAL)
  /// A requested refresh is stopping: Cancel has nothing left to do.
  Q_PROPERTY(bool stopping READ stopping NOTIFY changed FINAL)
  /// The requests done and known of the requested refreshes under way:
  /// "Refreshing… 3 of 9 requests".
  Q_PROPERTY(int progressDone READ progressDone NOTIFY changed FINAL)
  Q_PROPERTY(int progressTotal READ progressTotal NOTIFY changed FINAL)
  /// Each provider's refresh_status, prefixed with its network's label,
  /// in view::display_order: what Settings › Data sources lists.
  Q_PROPERTY(QStringList statusLines READ statusLines NOTIFY changed FINAL)

 public:
  /// How long a refresh may go without progress.
  static constexpr std::chrono::seconds stall_timeout = refresh_stall_timeout;
  static constexpr std::chrono::minutes progress_timeout =
      refresh_progress_timeout;

  /// `store`, `layers`, `toasts` and `timers` outlive the refresher; it is
  /// made and used on the Network's thread.
  CatalogRefresher(providers::CatalogStore& store, StationLayers& layers,
                   NotificationListModel& toasts, TimerSource& timers,
                   QObject* parent = nullptr);
  CatalogRefresher(const CatalogRefresher&) = delete;
  CatalogRefresher& operator=(const CatalogRefresher&) = delete;
  CatalogRefresher(CatalogRefresher&&) = delete;
  CatalogRefresher& operator=(CatalogRefresher&&) = delete;
  ~CatalogRefresher() override;

  /// Starts P's refresh, or joins the one under way (see the class
  /// comment). A requested call is recorded in state<P>().last_request,
  /// and a refusal logged.
  template <io::CatalogProvider P>
  RefreshStart refresh(RefreshTrigger trigger);

  /// A requested refresh of every provider (Settings' "Refresh now").
  Q_INVOKABLE void refreshNow();
  /// Stops every refresh under way.
  Q_INVOKABLE void cancel();

  template <io::CatalogProvider P>
  [[nodiscard]] const ProviderRefresh& state() const noexcept {
    return std::get<Slot<P>>(slots_).state;
  }

  [[nodiscard]] bool refreshing() const noexcept;
  [[nodiscard]] bool stopping() const noexcept;
  [[nodiscard]] int progressDone() const noexcept;
  [[nodiscard]] int progressTotal() const noexcept;
  [[nodiscard]] QStringList statusLines() const;

 Q_SIGNALS:
  /// A refresh started, progressed, was joined, stopped or ended, or a
  /// request was refused.
  void changed();

 private:
  /// Why a refresh is stopping.
  enum class Stopping : std::uint8_t { cancelled, silent, no_progress };

  /// One provider's refresh machinery. Its states:
  ///   idle        not running; no build_stop, no watch, stall clock off
  ///   building    running; build_stop set, progress watched, timer on
  ///   stopping    running, `stopping` set; build cancelled, no watch, timer
  ///               off; waits for the settle (cancelled, or a late value)
  ///   installing  running, phase installing (stopping or not); no watch,
  ///               timer off; the layer builds on the pool
  template <io::CatalogProvider P>
  struct Slot {
    /// Counts the refreshes, so a late callback of an earlier one is
    /// dropped (is_current).
    std::uint64_t generation = 0;
    providers::RefreshStop build_stop;
    /// Watches each refresh's settle in turn (setFuture).
    std::unique_ptr<QFutureWatcher<providers::Refreshed<P>>> settle_watcher;
    providers::ProgressWatch progress_watch;
    std::unique_ptr<StallClock> stall;
    /// Runs from the last request done.
    std::unique_ptr<Timer> progress;
    std::optional<Stopping> stopping;
    ProviderRefresh state;
  };

  template <io::CatalogProvider P>
  [[nodiscard]] Slot<P>& slot() noexcept {
    return std::get<Slot<P>>(slots_);
  }
  template <io::CatalogProvider P>
  void make_slot(TimerSource& timers);
  template <io::CatalogProvider P>
  RefreshStart start(RefreshTrigger trigger);
  template <io::CatalogProvider P>
  RefreshStart join(Slot<P>& s, RefreshTrigger trigger);
  template <io::CatalogProvider P>
  void watch_settle(Slot<P>& s,
                    const QFuture<providers::Refreshed<P>>& settled);
  /// How a refresh ends that `why` stopped.
  [[nodiscard]] static RefreshOutcome stopped_by(Stopping why);
  template <io::CatalogProvider P>
  void on_settle_finished();
  template <io::CatalogProvider P>
  void on_settled(Slot<P>& s, providers::Refreshed<P> refreshed);
  template <io::CatalogProvider P>
  void on_progress(Slot<P>& s, std::uint64_t generation,
                   fetch::Progress progress);
  template <io::CatalogProvider P>
  void stop(Slot<P>& s, Stopping why);
  template <io::CatalogProvider P>
  void finish(Slot<P>& s, RefreshOutcome outcome);
  template <io::CatalogProvider P>
  static void stop_watching(Slot<P>& s);
  template <io::CatalogProvider P>
  [[nodiscard]] static bool is_current(const Slot<P>& s,
                                       std::uint64_t generation) noexcept {
    return generation == s.generation and s.state.running.has_value();
  }
  /// The running refreshes the user asked for.
  template <class F>
  void for_each_requested(F f) const;

  providers::CatalogStore* store_;
  StationLayers* layers_;
  NotificationListModel* toasts_;
  /// One per core::AppNetworks entry.
  core::apply_types<core::map_types<core::AppNetworks, Slot>, std::tuple>
      slots_;
};

}  // namespace mov::app
