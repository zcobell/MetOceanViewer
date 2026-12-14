// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// How a continuation moves its result out of the future it is handed
// (data_providers.hpp): the one read of a QFuture outside the test driver
// that the no_blocking_calls gate allows (cmake/CheckBlockingCalls.cmake).

#include <QFuture>
#include <QtGlobal>

namespace mov::providers {

/// The result of a finished future, moved out (QFuture::takeResult). A
/// continuation's future is finished, so this never waits: a future that
/// is not ends the process (qFatal), in release builds too, rather than
/// block the thread.
template <class T>
[[nodiscard]] T take_finished(QFuture<T>& future) {
  if (not future.isFinished()) {
    qFatal("take_finished: the future is not finished");
  }
  return future.takeResult();
}

}  // namespace mov::providers
