// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// QML warnings as test failures, for every test that runs QML (the
// harness, the main window's GUI test). To QML, a binding that fails at run
// time (an unresolved type, an undefined property) is only a warning.

#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QQmlEngine>
#include <QQmlError>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <exception>
#include <utility>

namespace mov::test {

/// Fails the running test case (FAIL_CHECK) on each warning `engine`
/// reports, as it arrives. A test that provokes warnings on purpose calls
/// expect_warnings() first, then examines them with take_warnings(); any it
/// leaves untaken fail the test when the guard is destroyed. Destroy the
/// guard before the engine (declare it after).
class QmlWarnings {
 public:
  explicit QmlWarnings(QQmlEngine& engine)
      : connection_{QObject::connect(&engine, &QQmlEngine::warnings,
                                     [this](const QList<QQmlError>& warnings) {
                                       for (const QQmlError& warning :
                                            warnings) {
                                         report(warning.toString());
                                       }
                                     })} {}
  QmlWarnings(const QmlWarnings&) = delete;
  QmlWarnings& operator=(const QmlWarnings&) = delete;
  QmlWarnings(QmlWarnings&&) = delete;
  QmlWarnings& operator=(QmlWarnings&&) = delete;
  ~QmlWarnings() {
    QObject::disconnect(connection_);
    // Not while a failed REQUIRE unwinds: that failure is the one to see.
    if (std::uncaught_exceptions() == 0) {
      for (const QString& warning : std::as_const(expected_)) {
        FAIL_CHECK(
            "QML warning expected but not examined: " << warning.toStdString());
      }
    }
  }

  /// From now on, warnings are kept for take_warnings() instead of failing
  /// the test.
  void expect_warnings() noexcept { expecting_ = true; }

  /// The warnings kept since expect_warnings() or the last take_warnings().
  [[nodiscard]] QStringList take_warnings() {
    return std::exchange(expected_, {});
  }

 private:
  void report(const QString& warning) {
    if (expecting_) {
      expected_.push_back(warning);
    } else {
      FAIL_CHECK("QML warning: " << warning.toStdString());
    }
  }

  QMetaObject::Connection connection_;
  QStringList expected_;
  bool expecting_ = false;
};

}  // namespace mov::test
