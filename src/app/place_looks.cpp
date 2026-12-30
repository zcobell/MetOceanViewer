// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/place_looks.hpp"

#include <QAbstractItemModel>
#include <QFuture>
#include <QModelIndex>
#include <QObject>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/add_data.hpp"
#include "mov/app/model_inspection.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/task_watch.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/to_message.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/run_form.hpp"

namespace mov::app {

namespace {

/// What is to be looked at for `file`; nullopt for nothing.
[[nodiscard]] std::optional<view::PlaceQuestion> open_question(
    const AddFile& file) {
  const view::RunForm* const run = run_asked(file);
  return run != nullptr and view::places_of(*run) == nullptr
             ? view::question_of(*run)
             : std::nullopt;
}

}  // namespace

PlaceLooks::PlaceLooks(AddFileListModel& files, NetcdfQueue& queue,
                       TimerSource& timers, QObject* parent)
    : QObject{parent},
      files_{files},
      queue_{queue},
      timers_{timers},
      due_{timers.make_timer([this] { start_waiting(); })} {
  QObject::connect(&files_, &QAbstractItemModel::dataChanged, this,
                   [this](const QModelIndex& first, const QModelIndex& last) {
                     follow(first.row(), last.row());
                   });
  QObject::connect(&files_, &QAbstractItemModel::rowsRemoved, this,
                   &PlaceLooks::on_removed);
}

PlaceLooks::~PlaceLooks() { std::ranges::for_each(looks_, &stop); }

void PlaceLooks::follow(int first_row, int last_row) {
  // The list is not changed here, only what a look says of itself.
  const auto keys =
      core::to_vector(files_.files() | std::views::drop(first_row) |
                      std::views::take(last_row - first_row + 1) |
                      std::views::transform(&AddFile::key));
  std::ranges::for_each(
      keys, [this](std::uint64_t key) { follow(*files_.find(key)); });
}

void PlaceLooks::follow(AddFile& file) {
  const auto asked = open_question(file);
  const auto now = std::ranges::find(looks_, file.key, &Look::file);
  if (now != looks_.end()) {
    if (now->question == asked) {
      return;
    }
    stop(*now);
    looks_.erase(now);
  }
  file.look = LookState::none;
  if (asked) {
    looks_.push_back({.id = next_id_++,
                      .file = file.key,
                      .question = *asked,
                      .first = view::first_station_of(*run_asked(file))});
    due_->start(delay);
  }
}

void PlaceLooks::on_removed() {
  const auto gone = std::ranges::partition(looks_, [this](const Look& look) {
    return files_.find(look.file) != nullptr;
  });
  std::ranges::for_each(gone, &stop);
  looks_.erase(gone.begin(), gone.end());
}

void PlaceLooks::stop(const Look& look) {
  look.queued_stop.cancel();
  if (look.pool_stop) {
    look.pool_stop->store(true);
  }
}

PlaceLooks::Look* PlaceLooks::find(std::uint64_t id) {
  const auto found = std::ranges::find(looks_, id, &Look::id);
  return found == looks_.end() ? nullptr : std::to_address(found);
}

void PlaceLooks::start_waiting() {
  if (due_->active()) {
    return;  // the user goes on typing
  }
  // A loop: each start takes one of the places on the pool.
  for (Look& look : looks_) {
    const bool on_pool = look.question.station_file.has_value();
    if (not look.started and (not on_pool or on_pool_ < pool_looks)) {
      start(look);
    }
  }
}

void PlaceLooks::start(Look& look) {
  look.started = true;
  const auto running = [this, id = look.id] { on_running(id); };
  auto work = [path = path_of(*files_.find(look.file)),
               question = look.question,
               first = look.first](const io::ReadContext& ctx) {
    return find_places(path, question, first, ctx);
  };
  if (look.question.station_file) {
    look.pool_stop = std::make_shared<std::atomic<bool>>(false);
    ++on_pool_;
    watch(*this, start_on_global_pool(std::move(work), look.pool_stop), running,
          [this, id = look.id](QFuture<QueuedRead<view::PlaceAnswer>> task) {
            --on_pool_;
            on_found(id, providers::take_finished(task));
            start_waiting();
          });
    return;
  }
  const auto posted = queue_.look(std::move(work));
  look.queued_stop = posted.stop;
  look.queued = QFuture<void>{posted.result};
  watch(*this, posted.result, running,
        [this, id = look.id](QFuture<QueuedRead<view::PlaceAnswer>> task) {
          if (not task.isCanceled()) {
            on_found(id, providers::take_finished(task));
          }
        });
}

void PlaceLooks::on_running(std::uint64_t id) {
  Look* const look = find(id);
  if (look == nullptr) {
    return;
  }
  look->watchdog = timers_.make_timer([this, id] { on_watchdog(id); });
  look->watchdog->start(not_responding);
  const std::uint64_t key = look->file;
  files_.find(key)->look = LookState::running;
  files_.changed(key);
}

void PlaceLooks::on_watchdog(std::uint64_t id) {
  const Look* const look = find(id);
  if (look == nullptr) {
    return;
  }
  const std::uint64_t key = look->file;
  const bool on_queue = not look->question.station_file.has_value();
  const QFuture<void> task = look->queued;
  files_.find(key)->look = LookState::not_responding;
  files_.changed(key);
  if (on_queue) {
    Q_EMIT queueBlocked(key, task);
  }
}

void PlaceLooks::on_found(std::uint64_t id,
                          QueuedRead<view::PlaceAnswer> found) {
  const Look* const look = find(id);
  if (look == nullptr) {
    return;  // dropped
  }
  if (not found and is_stopped(found.error())) {
    return;  // the program ends
  }
  const std::uint64_t key = look->file;
  if (not found) {
    // Not of the answer, for which find_places has a value: it threw.
    Q_EMIT failed(key, to_message(found.error()));
    return;
  }
  AddFile& file = *files_.find(key);
  if (auto* const form =
          file.form ? std::get_if<view::RunForm>(&*file.form) : nullptr) {
    file.seen = file.seen and not view::is_in_doubt(*found);
    form->places = *std::move(found);
  }
  // Answered: the look goes by the rule.
  files_.changed(key);
}

}  // namespace mov::app
