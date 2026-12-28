// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Handing a value to a promise from a frame that must not throw.

#include <QPromise>
#include <QtGlobal>
#include <type_traits>
#include <utility>

namespace mov::providers::detail {

/// Adds `value` to `promise`. Qt's result store allocates; if that fails,
/// the process ends (qFatal), loudly and at once, rather than the future
/// finishing cancelled as though its owner had asked: no owner reads a
/// missing value as "out of memory", and a hang or a silent cancel would
/// hide it.
template <class T>
void add_result_or_die(QPromise<T>& promise,
                       std::type_identity_t<T>&& value) noexcept {
  try {
    promise.addResult(std::move(value));
  } catch (...) {
    qFatal("a promise could not store its result (out of memory)");
  }
}

}  // namespace mov::providers::detail
