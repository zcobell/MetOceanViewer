// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <QObject>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "mov/app/message.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/geo.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/view/run_form.hpp"

namespace mov::app {

class AddFileListModel;
class NetcdfQueue;
struct AddFile;

/// The looks for the stations of the outputs of ADCIRC that Add data asks
/// about: a worker finds out where an answer puts them (find_places), and the
/// file's form gets it.
///
/// It follows the list by one rule. A file has a look exactly while its form
/// asks something of its stations (view::question_of) that is not answered, and
/// the file needs options; the look is of that question. So a look is dropped,
/// and its task stopped, as soon as its question is answered, is another one,
/// or the file goes on or away; what a dropped look still finds is nobody's.
///
/// A look waits for `delay` without a change in the list, so that nothing is
/// looked at while the user types. One of a netCDF file runs on the netCDF
/// queue ahead of the reads, one of a station file on the pool, at most
/// pool_looks at once. AddFile::look says how it goes.
///
/// GUI thread. Built before whatever else follows the list, which then finds
/// AddFile::look up to date.
class PlaceLooks final : public QObject {
  Q_OBJECT

 public:
  static constexpr std::chrono::milliseconds delay{300};
  /// How long a look runs before it is not responding.
  static constexpr std::chrono::seconds not_responding{30};
  static constexpr std::size_t pool_looks = 2;

  /// Each must outlive the object.
  PlaceLooks(AddFileListModel& files, NetcdfQueue& queue, TimerSource& timers,
             QObject* parent = nullptr);
  PlaceLooks(const PlaceLooks&) = delete;
  PlaceLooks& operator=(const PlaceLooks&) = delete;
  PlaceLooks(PlaceLooks&&) = delete;
  PlaceLooks& operator=(PlaceLooks&&) = delete;
  /// Stops every look.
  ~PlaceLooks() override;

 Q_SIGNALS:
  /// The look of file `key` threw, as `message` says: no answer of the user is
  /// at fault. (Not the ReadError: GCC warns falsely of its copy in moc's file,
  /// -Wmaybe-uninitialized at -O3.)
  void failed(quint64 key, const mov::app::Message& message);
  /// The look of file `key` is not responding, and nothing else of the netCDF
  /// queue runs before `task` ends.
  void queueBlocked(quint64 key, const QFuture<void>& task);

 private:
  struct Look {
    /// Names the look: a file can have one after another.
    std::uint64_t id;
    std::uint64_t file;
    view::PlaceQuestion question;
    std::optional<core::Xy> first;
    /// Its task was given to the queue or the pool.
    bool started = false;
    providers::TaskStop queued_stop = {};
    std::shared_ptr<std::atomic<bool>> pool_stop = nullptr;
    /// The task, of one on the queue.
    QFuture<void> queued = {};
    std::unique_ptr<Timer> watchdog = nullptr;
  };

  /// The rule, for the files of these rows.
  void follow(int first_row, int last_row);
  void follow(AddFile& file);
  /// Drops the looks of files that are gone.
  void on_removed();
  static void stop(const Look& look);
  [[nodiscard]] Look* find(std::uint64_t id);

  /// Starts the looks that wait, as many as may run.
  void start_waiting();
  void start(Look& look);
  void on_running(std::uint64_t id);
  void on_watchdog(std::uint64_t id);
  void on_found(std::uint64_t id, QueuedRead<view::PlaceAnswer> found);

  AddFileListModel& files_;
  NetcdfQueue& queue_;
  TimerSource& timers_;
  std::vector<Look> looks_;
  std::uint64_t next_id_ = 1;
  /// Those on the pool, the dropped ones that have not ended yet too.
  std::size_t on_pool_ = 0;
  std::unique_ptr<Timer> due_;
};

}  // namespace mov::app
