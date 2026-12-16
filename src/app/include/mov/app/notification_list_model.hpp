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
#include <vector>

#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"

namespace mov::app {

/// The toasts on screen (docs/gui-design.md §4.6), shown bottom center.
/// Its rows are the visible toasts, oldest first: at most `max_visible`;
/// a later toast waits and is shown, in order, when a row frees. An error
/// stays until dismissed; any other toast leaves `lifetime` after it is
/// shown (a TimerSource timer, so tests drive it). QML acts on a row by
/// its index, which the model checks against its rows; no handle crosses.
/// Each new toast is announced by the toast area (Accessible.announce).
class NotificationListModel final : public QAbstractListModel {
  Q_OBJECT

 public:
  enum Role : int {
    KindRole = Qt::UserRole + 1,  ///< Toast::Kind
    TitleRole,
    BodyRole,
    DetailsRole,
    ActionsRole,  ///< the actions' labels, a QStringList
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

  /// Shows `toast`, or queues it behind the visible ones.
  void post(Toast toast);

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

  void show(Toast toast);
  void remove_row(std::size_t row);
  void expire(std::uint64_t id);
  /// A source's ToastSource::withdrawn: removes its toasts about `token`.
  void on_withdrawn(std::uint64_t token);
  /// Shows waiting toasts while there is room.
  void promote();

  TimerSource* timers_;
  std::vector<Shown> shown_;
  std::deque<Toast> waiting_;
  std::uint64_t next_id_ = 0;
};

}  // namespace mov::app
