// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The session's result cache (docs/providers-design.md §6.5): on the
// Network's thread only, keyed by request (regular values), values immutable
// once inserted, bounded by estimated bytes and entries, least recently used
// out first. A hit hands each consumer its own copy, so no future is shared.

#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <typeindex>
#include <typeinfo>
#include <utility>

#include "mov/fetch/error.hpp"

namespace mov::providers::detail {

class ResultCache {
 public:
  ResultCache(std::size_t max_bytes, std::size_t max_entries)
      : max_bytes_{max_bytes}, max_entries_{max_entries} {}

  /// The value cached for `request`, or nullptr; a hit becomes the most
  /// recently used.
  template <class R, class V>
  [[nodiscard]] std::shared_ptr<const fetch::Fetched<V>> find(
      const R& request) {
    const std::type_index type{typeid(Key<R, V>)};
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
      if (it->type == type and
          *static_cast<const R*>(it->request.get()) == request) {
        entries_.splice(entries_.begin(), entries_, it);
        return std::static_pointer_cast<const fetch::Fetched<V>>(
            entries_.front().value);
      }
    }
    return nullptr;
  }

  /// Caches a result (replacing one of the same request), then drops the
  /// least recently used entries past the bounds. A value larger than the
  /// whole cache is not kept.
  template <class R, class V>
  void insert(R request, fetch::Fetched<V> value, std::size_t bytes) {
    if (bytes > max_bytes_ or max_entries_ == 0) {
      return;
    }
    erase<R, V>(request);
    entries_.push_front(Entry{
        .type = std::type_index{typeid(Key<R, V>)},
        .request = std::make_shared<const R>(std::move(request)),
        .value = std::make_shared<const fetch::Fetched<V>>(std::move(value)),
        .bytes = bytes});
    bytes_ += bytes;
    while (bytes_ > max_bytes_ or entries_.size() > max_entries_) {
      bytes_ -= entries_.back().bytes;
      entries_.pop_back();
    }
  }

  [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
  [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }

 private:
  /// The cache key's type: a request type and the value it gives.
  template <class R, class V>
  struct Key {};

  struct Entry {
    std::type_index type;
    std::shared_ptr<const void> request;
    std::shared_ptr<const void> value;
    std::size_t bytes;
  };

  template <class R, class V>
  void erase(const R& request) {
    const std::type_index type{typeid(Key<R, V>)};
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
      if (it->type == type and
          *static_cast<const R*>(it->request.get()) == request) {
        bytes_ -= it->bytes;
        entries_.erase(it);
        return;
      }
    }
  }

  std::size_t max_bytes_;
  std::size_t max_entries_;
  std::size_t bytes_ = 0;
  std::list<Entry> entries_;
};

}  // namespace mov::providers::detail
