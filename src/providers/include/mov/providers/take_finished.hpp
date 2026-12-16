// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// How a continuation moves its result out of the future it is handed
// (data_providers.hpp): the one read of a QFuture outside the test driver
// that the no_blocking_calls gate allows (cmake/CheckBlockingCalls.cmake).

#include <QFuture>
#include <QtGlobal>
#include <type_traits>

namespace mov::providers {

/// The result of a finished future, moved out (QFuture::takeResult). A
/// continuation's future is finished, so this never waits: a future that
/// is not ends the process (qFatal), in release builds too, rather than
/// block the thread. `T` moves without throwing: Qt takes the result out
/// of its store with std::move_if_noexcept, so a copyable type whose move
/// may throw (one holding a std::map, under MSVC's library, unless it
/// declares a noexcept move) would be deep-copied at every hand-over.
template <class T>
[[nodiscard]] T take_finished(QFuture<T>& future) {
  static_assert(std::is_nothrow_move_constructible_v<T>,
                "take_finished: give the type a noexcept move");
  if (not future.isFinished()) {
    qFatal("take_finished: the future is not finished");
  }
  return future.takeResult();
}

}  // namespace mov::providers
