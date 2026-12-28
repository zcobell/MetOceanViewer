// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QVariant>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <vector>

#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"

namespace mov::app {

/// The toasts on screen (docs/gui-design.md §4.6), shown bottom center.
/// Its rows are the visible toasts, oldest first: at most `max_visible`;
/// a later toast waits and is shown, in order, when a row frees. A toast
/// posted while an identical one (same kind, title and body) waits takes
/// that one's place instead of queueing a duplicate. An error stays until
/// dismissed; any other toast leaves `lifetime` after it is shown (a
/// TimerSource timer, so tests drive it). QML acts on a row by its index,
/// which the model checks against its rows; no handle crosses. Each new
/// toast is announced by the house Toast (Accessible.announce) when its
/// delegate is created.
class NotificationListModel final : public QAbstractListModel {
  Q_OBJECT

 public:
  enum Role : int {
    /// A Toast::Kind, as an int: bound as it is to the house Toast's
    /// `kind`, whose Kind enum mirrors Toast::Kind's order.
    KindRole = Qt::UserRole + 1,
    TitleRole,
    BodyRole,
    DetailsRole,
    ActionsRole,  ///< the actions' labels, a QStringList (empty: none)
    /// The work's fraction done, 0 to 1, where its extent is known; no
    /// value otherwise.
    ProgressRole,
  };

  static constexpr std::size_t max_visible = 3;
  static constexpr std::chrono::milliseconds lifetime{6000};

  explicit NotificationListModel(TimerSource& timers,
                                 QObject* parent = nullptr);
  NotificationListModel(const NotificationListModel&) = delete;
  NotificationListModel& operator=(const NotificationListModel&) = delete;
  NotificationListModel(NotificationListModel&&) = delete;
  NotificationListModel& operator=(NotificationListModel&&) = delete;
  ~NotificationListModel() override;

  /// Shows `toast`, or queues it behind the visible ones (in place of an
  /// identical waiting toast).
  void post(Toast toast);
  /// Replaces the toast about `toast`'s origin (its source and request),
  /// shown or waiting, in place: one about work under way that moves on, or
  /// that becomes its done toast. A shown toast without work leaves
  /// `lifetime` after the update (an error stays). Whether there was one:
  /// with none (the user closed it), nothing changes. `toast` must have an
  /// origin.
  [[nodiscard]] bool update(Toast toast);

  /// Closes the toast in `row`; a row that does not exist is ignored.
  Q_INVOKABLE void dismiss(int row);
  /// Closes the toast in `row` and hands its action `action` to the
  /// action's source, if the source still exists. Out-of-range indices are
  /// ignored.
  Q_INVOKABLE void act(int row, int action);

  /// Toasts posted and not yet shown.
  [[nodiscard]] std::size_t waiting() const noexcept { return waiting_.size(); }

  // No default arguments on overrides: a call through the model's own
  // type names them; one through QAbstractItemModel gets Qt's.
  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 private:
  struct Shown {
    std::uint64_t id;
    Toast toast;
    /// Null for an error, which stays until dismissed.
    std::unique_ptr<Timer> expiry;
  };

  /// `row` as an index into the rows, if it is one.
  [[nodiscard]] std::optional<std::size_t> checked_row(int row) const noexcept;
  void show(Toast toast);
  /// The timer that takes shown toast `id` away: none for an error or a
  /// toast about work under way, which stay.
  [[nodiscard]] std::unique_ptr<Timer> expiry_of(std::uint64_t id,
                                                 const Toast& toast);
  void remove_row(std::size_t row);
  void expire(std::uint64_t id);
  /// ToastSource::withdrawn: removes the toasts of `source` about
  /// `generation`, shown or waiting.
  void on_withdrawn(const ToastSource* source, RequestGeneration generation);
  /// Shows waiting toasts while there is room.
  void promote();

  TimerSource* timers_;
  std::vector<Shown> shown_;
  std::deque<Toast> waiting_;
  std::uint64_t next_id_ = 0;
};

}  // namespace mov::app
