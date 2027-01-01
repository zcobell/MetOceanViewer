// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>
#include <vector>

namespace mov::view {

/// Puts `value` first in `list`, a list of what was used last, once, and keeps
/// at most `most` of them.
template <class T>
void put_first(std::vector<T>& list, T value, std::size_t most) {
  std::erase(list, value);
  list.insert(list.begin(), std::move(value));
  const std::size_t kept = std::min(list.size(), most);
  list.erase(std::next(list.begin(), static_cast<std::ptrdiff_t>(kept)),
             list.end());
}

}  // namespace mov::view
