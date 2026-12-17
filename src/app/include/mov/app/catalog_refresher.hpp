// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFutureWatcherBase>
#include <QObject>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>

#include "mov/app/notification_list_model.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/progress.hpp"
#include "mov/view/network_rows.hpp"

namespace mov::app {

/// The refreshed catalog replaced the one in use (its layer is installed).
struct RefreshAccepted {
  std::size_t stations;
  /// The stations of the catalog it replaced.
  std::size_t previous;
  /// Writing it to the cache failed: it is used this session only.
  std::optional<io::Error> write_error;
};
/// The catalog in use stays: why (providers::RefreshProblem).
struct RefreshKept {
  providers::RefreshProblem problem;
};
/// The user cancelled it before its build finished.
struct RefreshCancelled {};
/// No request finished for CatalogRefresher::stall_timeout, so it was
/// stopped.
struct RefreshStalled {};
/// The refreshed catalog was accepted (and written to the cache), but its
/// layer could not be built: the old layer stays this session.
struct RefreshLayerFailed {
  fetch::Thrown thrown;
};
/// How a refresh ended.
using RefreshOutcome =
    std::variant<RefreshAccepted, RefreshKept, RefreshCancelled, RefreshStalled,
                 RefreshLayerFailed>;

/// Who asked for a refresh: the startup, because the catalog is stale
/// (silent), or the user, under Settings › Data sources (its progress shown,
/// its end told in a toast).
enum class RefreshTrigger : std::uint8_t { background, requested };

/// A refresh under way.
struct RefreshRunning {
  /// The user asked for it (or for this provider while it ran).
  bool requested;
  /// The build's last progress, "3 of 9 requests"; nullopt before its
  /// first.
  std::optional<fetch::Progress> progress;
};

/// One provider's refresh: under way or not, and how the last one ended.
struct ProviderRefresh {
  std::optional<RefreshRunning> running;
  std::optional<RefreshOutcome> last;
};

/// Refreshes the station catalogs (docs/gui-design.md §4.5): one refresh
/// per provider at a time, from the catalog StationLayers has installed;
/// an accepted catalog is built into a layer on the pool and installed.
///
/// - **Background** refreshes (the startup's, for a stale catalog) are
///   silent: their outcome is state() and the log.
/// - **Requested** ones (Settings › Data sources, refreshNow()) show their
///   progress (refreshing, progressDone, progressTotal) and end in a toast,
///   except a cancel, which the user made.
/// - **A request while one runs** joins it: the running refresh becomes a
///   requested one, and no second starts. A request while one is stopping
///   (cancelled or stalled, its settle not yet in) is refused.
/// - **Stall:** a refresh whose build reports no progress for stall_timeout
///   (a TimerSource timer) is stopped and ends RefreshStalled. The Network's
///   per-exchange limits still apply; this covers the waits they do not
///   (the origin gate, cool-downs).
/// - **Cancel** stops the build (RefreshStop): the refresh then ends
///   RefreshCancelled. A build that had finished is not stopped: its
///   settle runs on, writes the cache, and its outcome arrives as usual.
///
/// Progress is watched on the Network's thread, which is this object's
/// (the GUI thread); the watch is dropped when the refresh stops or
/// settles, so no progress is heard after either. Nothing here is a kept
/// chain: the settle is a pool future, never cancelled, observed by a
/// QFutureWatcher this object owns (its value or its cancel). Not by
/// then(this).onCanceled(this): destroying the context cancels the then()
/// stage, and Qt would then run the onCanceled handler on the object being
/// destroyed.
///
/// Registered for QML by ui as the uncreatable type `CatalogRefresher`.
/// Not final: QML's registration derives from it.
class CatalogRefresher : public QObject {
  Q_OBJECT
  /// A refresh is under way.
  Q_PROPERTY(bool refreshing READ refreshing NOTIFY changed FINAL)
  /// The requests done and known of every refresh under way: "Refreshing…
  /// 3 of 9 requests".
  Q_PROPERTY(int progressDone READ progressDone NOTIFY changed FINAL)
  Q_PROPERTY(int progressTotal READ progressTotal NOTIFY changed FINAL)

 public:
  /// How long a refresh may go without progress.
  static constexpr std::chrono::seconds stall_timeout{120};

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
  /// comment). False when there is nothing to refresh from (P's layer is
  /// not installed yet) or P's refresh is stopping.
  template <io::CatalogProvider P>
  bool refresh(RefreshTrigger trigger);

  /// A requested refresh of every provider (Settings' "Refresh now").
  Q_INVOKABLE void refreshNow();
  /// Stops every refresh under way.
  Q_INVOKABLE void cancel();

  /// The provider's refresh; `source` is a catalog provider.
  [[nodiscard]] const ProviderRefresh& state(core::DataSource source) const;

  [[nodiscard]] bool refreshing() const noexcept;
  [[nodiscard]] int progressDone() const noexcept;
  [[nodiscard]] int progressTotal() const noexcept;

 Q_SIGNALS:
  /// A refresh started, progressed, was joined, stopped or ended.
  void changed();

 private:
  /// Why a refresh is stopping.
  enum class Stopping : std::uint8_t { cancelled, stalled };

  struct Slot {
    core::DataSource source;
    /// Counts the refreshes, so a late callback of an earlier one is
    /// dropped.
    std::uint64_t generation = 0;
    providers::RefreshStop stop;
    /// Watches the settle of the refresh under way (a
    /// QFutureWatcher<Refreshed<P>>); replaced by the next refresh.
    std::unique_ptr<QFutureWatcherBase> settle;
    providers::ProgressWatch watch;
    std::unique_ptr<Timer> stall;
    std::optional<Stopping> stopping;
    ProviderRefresh state;
  };

  [[nodiscard]] Slot& slot(core::DataSource source);
  template <io::CatalogProvider P>
  void on_settled(std::uint64_t generation, providers::Refreshed<P> refreshed);
  void on_progress(Slot& s, std::uint64_t generation, fetch::Progress progress);
  void on_canceled(Slot& s, std::uint64_t generation);
  void stop(Slot& s, Stopping why);
  void finish(Slot& s, RefreshOutcome outcome);

  providers::CatalogStore* store_;
  StationLayers* layers_;
  NotificationListModel* toasts_;
  std::array<Slot, view::network_table.size()> slots_;
};

}  // namespace mov::app
