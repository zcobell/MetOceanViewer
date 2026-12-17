// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The QGuiApplication of the ui tests' main: QGuiApplication, plus, while a
// benchmark asks for it, the longest single event dispatch on the GUI
// thread (QCoreApplication::notify), with its receiver's class and the
// event's type (bench_catalog_refresh.cpp). Off, it only forwards.

#include <QByteArray>
#include <QElapsedTimer>
#include <QEvent>
#include <QGuiApplication>
#include <QMetaEnum>
#include <QMetaObject>
#include <QObject>
#include <QThread>
#include <QtTypes>

namespace mov::test {

/// The longest dispatch since TimedApplication::start_timing().
struct LongestDispatch {
  qint64 nanoseconds = 0;
  QByteArray receiver;
  QByteArray event;
};

class TimedApplication final : public QGuiApplication {
 public:
  using Longest = LongestDispatch;
  using QGuiApplication::QGuiApplication;

  /// Clears the record and times every GUI-thread dispatch from now.
  static void start_timing() {
    longest_ = Longest{};
    timing_ = true;
  }
  /// Stops timing and returns the record.
  static Longest stop_timing() {
    timing_ = false;
    return longest_;
  }

  bool notify(QObject* receiver, QEvent* event) override {
    if (not timing_ or QThread::currentThread() != thread()) {
      return QGuiApplication::notify(receiver, event);
    }
    // Read before the dispatch: it may delete both.
    const char* name = receiver->metaObject()->className();
    const QEvent::Type type = event->type();
    QElapsedTimer clock;
    clock.start();
    const bool handled = QGuiApplication::notify(receiver, event);
    const qint64 took = clock.nsecsElapsed();
    if (took > longest_.nanoseconds) {
      const char* key = QMetaEnum::fromType<QEvent::Type>().valueToKey(type);
      longest_ = Longest{.nanoseconds = took,
                         .receiver = QByteArray{name},
                         .event = key != nullptr
                                      ? QByteArray{key}
                                      : QByteArray::number(static_cast<int>(type))};
    }
    return handled;
  }

 private:
  // GUI thread only.
  inline static bool timing_ = false;
  inline static Longest longest_;
};

}  // namespace mov::test
