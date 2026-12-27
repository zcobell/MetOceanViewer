// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Used by tests that link Qt6::Quick and Qt6::GuiPrivate (Qt's platform input
// API).

#include <private/qguiapplication_p.h>
#include <qpa/qwindowsysteminterface.h>

#include <QCoreApplication>
#include <QEvent>
#include <QEventPoint>
#include <QInputDevice>
#include <QList>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPoint>
#include <QPointF>
#include <QPointingDevice>
#include <QQuickWindow>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QWheelEvent>
#include <chrono>
#include <memory>

namespace mov::test {

/// A finger on a touch screen, in window coordinates.
// Not initialized here: each field is named where one is made.
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
struct Finger {
  int id;
  QPointF at;
  QEventPoint::State state;
};

/// A user's mouse, touchpad and touch screen over one window, in window
/// coordinates. Mouse and touch events go the way a platform's do
/// (QWindowSystemInterface, synchronously), so what depends on the events
/// before (a press's place, a speed, a double click) is Qt's own doing.
///
/// The events have a clock of their own: each comes 16 ms after the last, a
/// press a second after, so no two clicks are a double click but
/// double_click()'s. It goes on from
/// one window to the next: Qt measures a speed from the last event of the
/// device, whoever got it. A QML Timer does not run by it.
class Pointer {
 public:
  explicit Pointer(QQuickWindow& window) : window_{&window} {
    QWindowSystemInterface::registerInputDevice(touch_screen_.get());
    // Beside the window: Qt Quick hovers what a new window has where the last
    // one's pointer was. Not far away, for the way back counts as a speed.
    QGuiApplicationPrivate::lastCursorPosition =
        window.mapToGlobal(QPointF{-1.0, -1.0});
  }

  /// To `position`, no button down: what is under it is hovered, what was
  /// under it no longer.
  void hover(QPointF position) {
    send_mouse(QEvent::MouseMove, position, Qt::NoButton, Qt::NoButton);
  }

  /// It stays where it is, and Qt Quick looks anew at what lies under it, as
  /// before each frame on a screen.
  void rest() {
    QMouseEvent event{QEvent::MouseMove,
                      at_,
                      at_,
                      window_->mapToGlobal(at_),
                      Qt::NoButton,
                      Qt::NoButton,
                      Qt::NoModifier};
    event.setTimestamp(tick());
    QCoreApplication::sendEvent(window_, &event);
  }

  /// `button` goes down at `position`, moves to one while down, and comes up.
  void press(QPointF position, Qt::MouseButton button = Qt::LeftButton,
             Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    clock_ += std::chrono::seconds{1};
    send_mouse(QEvent::MouseButtonPress, position, button, button, modifiers);
  }
  void drag_to(QPointF position) {
    send_mouse(QEvent::MouseMove, position, Qt::NoButton, Qt::LeftButton);
  }
  void release(QPointF position, Qt::MouseButton button = Qt::LeftButton,
               Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    send_mouse(QEvent::MouseButtonRelease, position, button, Qt::NoButton,
               modifiers);
  }

  void click(QPointF position, Qt::MouseButton button = Qt::LeftButton,
             Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    press(position, button, modifiers);
    release(position, button, modifiers);
  }
  /// Two clicks of the left button, the second right after the first.
  void double_click(QPointF position) {
    click(position);
    send_mouse(QEvent::MouseButtonPress, position, Qt::LeftButton,
               Qt::LeftButton);
    release(position);
  }

  /// From `from` by `by` in ten moves, let go in motion.
  void drag(QPointF from, QPointF by) {
    hold_after_drag(from, by);
    release(from + by);
  }
  /// The same, the button still down at the end.
  void hold_after_drag(QPointF from, QPointF by) {
    hover(from);
    press(from);
    constexpr int moves = 10;
    for (int i = 1; i <= moves; ++i) {
      drag_to(from + (by * i / moves));
    }
  }

  /// The wheel turns by `angle` at `position` (a notch is 120, up and away
  /// from the user is positive).
  void wheel(QPointF position, int angle,
             Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    send_wheel(position, angle, modifiers,
               *QPointingDevice::primaryPointingDevice());
  }
  /// The same from two fingers on the touchpad.
  void scroll(QPointF position, int angle,
              Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    send_wheel(position, angle, modifiers, *touchpad_);
  }

  /// Two fingers on the touchpad spread to `scale` times their distance over
  /// `position`, as macOS and Wayland report it: the place does not move.
  void pinch(QPointF position, double scale) {
    const auto send = [&](Qt::NativeGestureType type, double value) {
      QNativeGestureEvent event{type,     touchpad_.get(),
                                2,        position,
                                position, window_->mapToGlobal(position),
                                value,    QPointF{}};
      event.setTimestamp(tick());
      QCoreApplication::sendEvent(window_, &event);
    };
    send(Qt::BeginNativeGesture, 0.0);
    send(Qt::ZoomNativeGesture, scale - 1.0);
    send(Qt::EndNativeGesture, 0.0);
  }

  /// What every finger on the touch screen does now.
  void touch(const QList<Finger>& fingers) {
    // Qt Quick merges a frame's moves otherwise, and tests turn no frames. It
    // reads this once, at the first touch.
    qputenv("QML_NO_TOUCH_COMPRESSION", "1");
    constexpr QSizeF fingertip{4.0, 4.0};
    QList<QWindowSystemInterface::TouchPoint> points;
    for (const Finger& finger : fingers) {
      QWindowSystemInterface::TouchPoint point;
      point.id = finger.id;
      point.area = QRectF{QPointF{}, fingertip};
      point.area.moveCenter(window_->mapToGlobal(finger.at));
      point.state = finger.state;
      point.pressure = 1.0;
      points.push_back(point);
    }
    static_cast<void>(QWindowSystemInterface::handleTouchEvent<Delivery>(
        window_, tick(), touch_screen_.get(), points));
  }

 private:
  using Delivery = QWindowSystemInterface::SynchronousDelivery;

  [[nodiscard]] static std::unique_ptr<QPointingDevice> make_device(
      const QString& name, qint64 id, QInputDevice::DeviceType type) {
    constexpr int most_fingers = 5;
    return std::make_unique<QPointingDevice>(
        name, id, type, QPointingDevice::PointerType::Finger,
        QInputDevice::Capability::Position, most_fingers, 0);
  }

  [[nodiscard]] static unsigned long tick() {
    clock_ += std::chrono::milliseconds{16};
    return static_cast<unsigned long>(clock_.count());
  }

  void send_mouse(QEvent::Type type, QPointF position, Qt::MouseButton button,
                  Qt::MouseButtons buttons,
                  Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    at_ = position;
    static_cast<void>(QWindowSystemInterface::handleMouseEvent<Delivery>(
        window_, tick(), position, window_->mapToGlobal(position), buttons,
        button, type, modifiers));
  }

  void send_wheel(QPointF position, int angle, Qt::KeyboardModifiers modifiers,
                  const QPointingDevice& device) {
    QWheelEvent event{position,
                      window_->mapToGlobal(position),
                      QPoint{},
                      QPoint{0, angle},
                      Qt::NoButton,
                      modifiers,
                      Qt::NoScrollPhase,
                      false,
                      Qt::MouseEventNotSynthesized,
                      &device};
    event.setTimestamp(tick());
    QCoreApplication::sendEvent(window_, &event);
  }

  QQuickWindow* window_;
  std::unique_ptr<QPointingDevice> touchpad_ =
      make_device(QStringLiteral("test touchpad"), 1001,
                  QInputDevice::DeviceType::TouchPad);
  std::unique_ptr<QPointingDevice> touch_screen_ =
      make_device(QStringLiteral("test touch screen"), 1002,
                  QInputDevice::DeviceType::TouchScreen);
  static inline std::chrono::milliseconds clock_{1000};
  /// Where the mouse is.
  QPointF at_;
};

}  // namespace mov::test
