// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/frame_timers.hpp"

#include <QMetaObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtLogging>
#include <chrono>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "mov/app/timer.hpp"

namespace mov::ui {

/// Runs callbacks in the window's next frame: an item without a picture whose
/// polish they are. Qt Quick polishes on the GUI thread at the start of a
/// frame, after it has delivered the pointer's last move, and goes on until no
/// item asks for more. So whatever a callback changes, and what follows from
/// that (a new pane, a wider gutter, the lines' paths), is in the same frame.
///
/// If callbacks ask for others without end, Qt would go on for 10,000 polishes,
/// with the event loop held up. So most_rounds of them are a frame's; what is
/// left waits for a turn of the event loop and the frame after it.
class FramePacer final : public QQuickItem {
 public:
  using Callback = std::function<void()>;

  [[nodiscard]] bool has_frames() const {
    return window() != nullptr and window()->isExposed();
  }

  /// `callback` is forgotten if its owner has let go of it by then.
  void run_in_next_frame(const std::shared_ptr<const Callback>& callback) {
    callbacks_.push_back(callback);
    polish();
  }

 protected:
  void updatePolish() override {
    if (rounds_ == most_rounds) {
      if (not std::exchange(warned_, true)) {
        qWarning("chart: a frame's timers start each other again and again");
      }
      QMetaObject::invokeMethod(
          this,
          [this] {
            rounds_ = 0;
            polish();
          },
          Qt::QueuedConnection);
      return;
    }
    ++rounds_;
    // One that a callback adds has a polish of its own, in this frame.
    for (const auto& waiting : std::exchange(callbacks_, {})) {
      if (const auto callback = waiting.lock()) {
        (*callback)();
      }
    }
  }

  void itemChange(ItemChange change, const ItemChangeData& data) override {
    if (change == ItemSceneChange) {
      disconnect(frame_end_);
      if (data.window != nullptr) {
        // The end of a frame's polishing. The render thread emits it while the
        // GUI thread waits for it, so rounds_ has one user at a time.
        frame_end_ = connect(
            data.window, &QQuickWindow::beforeSynchronizing, this,
            [this] { rounds_ = 0; }, Qt::DirectConnection);
      }
    }
    QQuickItem::itemChange(change, data);
  }

 private:
  // A chart that settles takes two or three.
  static constexpr int most_rounds = 8;

  std::vector<std::weak_ptr<const Callback>> callbacks_;
  int rounds_ = 0;  ///< the polishes of this frame
  bool warned_ = false;
  QMetaObject::Connection frame_end_;
};

namespace {

class FrameTimer final : public app::Timer {
 public:
  FrameTimer(app::TimerSource& timers, FramePacer& pacer,
             std::function<void()> on_fire)
      : pacer_{&pacer},
        on_fire_{
            std::make_shared<const std::function<void()>>(std::move(on_fire))},
        timer_{timers.make_timer([this] { fire(); })} {}

  void start(std::chrono::milliseconds delay) override {
    in_frame_.reset();
    if (delay > std::chrono::milliseconds{0} or pacer_ == nullptr or
        not pacer_->has_frames()) {
      timer_->start(delay);
      return;
    }
    timer_->start(FrameTimerSource::longest_wait);
    in_frame_ =
        std::make_shared<const FramePacer::Callback>([this] { fire(); });
    pacer_->run_in_next_frame(in_frame_);
  }
  void stop() override {
    in_frame_.reset();
    timer_->stop();
  }
  /// The other timer runs along with a frame's.
  [[nodiscard]] bool active() const override { return timer_->active(); }

 private:
  void fire() {
    stop();
    // The callback may destroy this timer.
    const auto callback = on_fire_;
    (*callback)();
  }

  QPointer<FramePacer> pacer_;
  std::shared_ptr<const std::function<void()>> on_fire_;
  /// Set while a frame is waited for: the pacer calls it unless it is gone.
  std::shared_ptr<const FramePacer::Callback> in_frame_;
  std::unique_ptr<app::Timer> timer_;
};

}  // namespace

FrameTimerSource::FrameTimerSource(app::TimerSource& timers)
    : timers_{&timers}, pacer_{std::make_unique<FramePacer>()} {}

FrameTimerSource::~FrameTimerSource() = default;

void FrameTimerSource::follow(QQuickWindow& window) {
  pacer_->setParentItem(window.contentItem());
}

std::unique_ptr<app::Timer> FrameTimerSource::make_timer(
    std::function<void()> on_fire) {
  return std::make_unique<FrameTimer>(*timers_, *pacer_, std::move(on_fire));
}

}  // namespace mov::ui
