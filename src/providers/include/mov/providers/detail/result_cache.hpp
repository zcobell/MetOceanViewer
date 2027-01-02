// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The session's result cache (docs/providers-design.md §6.5): on the
// Network's thread only, keyed by request (regular values), values immutable
// once inserted, bounded by estimated bytes and entries (at most
// NetworkOptions::cache_entries, so a lookup scans a short list), least
// recently used out first.
//
// The Network's thread never copies a value: the job copies it on the
// pool, inside the merge task, only when the cache would keep it (enabled()
// and the byte bound, read on the Network's thread), and inserts a
// shared_ptr to it. A hit hands
// that shared_ptr to a pool task, which makes the consumer's own copy
// there. Consumers own their values (no future and no value is shared),
// and the O(n) copy is the pool's.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <list>
#include <memory>
#include <optional>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <variant>

#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/providers/network.hpp"

namespace mov::providers::detail {

/// A cached result: the value (shared, immutable), its trail, and when its
/// fetch began, by the Network's clock: what the service had then is in it,
/// and what came to it later may not be.
template <class V>
struct Cached {
  std::shared_ptr<const V> value;
  fetch::Trail trail;
  core::Time asked;
};

/// Whether a fetch with this trail may be cached: a lenient fetch that lost
/// a unit or a chain is not the whole answer.
[[nodiscard]] inline bool complete(const fetch::Trail& trail) {
  return fetch::lost_units(trail).empty();
}

/// The trail a hit reports: what the data says (io warnings, absent slots,
/// NDBC fallbacks), not what this fetch cost (no stats, retries or
/// cool-downs: a hit sent nothing).
[[nodiscard]] inline fetch::Trail as_hit(fetch::Trail trail) {
  std::erase_if(trail.warnings, [](const fetch::Warning& w) {
    const auto* f = std::get_if<fetch::FetchWarning>(&w);
    return f != nullptr and (std::holds_alternative<fetch::Retried>(*f) or
                             std::holds_alternative<fetch::CooledDown>(*f));
  });
  trail.stats = {};
  return trail;
}

/// How long a kept result answers its request.
struct CacheTerm {
  /// Whether the range was over, and its data in, when it was asked for: then
  /// the result answers for the whole session.
  bool settled;
  /// How often the service has new data (io::wire::OriginRow): until then
  /// asking again brings nothing, so every result answers, even to a fetch
  /// that is to renew it.
  std::chrono::milliseconds update_interval{0};

  /// Whether a result of this term answers anything.
  [[nodiscard]] constexpr bool worth_keeping() const noexcept {
    return settled or update_interval > std::chrono::milliseconds{0};
  }
  /// From when the service may have newer data than a result asked for at
  /// `asked` (fetch::Fetched::newer_from).
  [[nodiscard]] constexpr std::optional<core::Time> newer_from(
      core::Time asked) const noexcept {
    return not settled and update_interval > std::chrono::milliseconds{0}
               ? std::optional{asked + update_interval}
               : std::nullopt;
  }
  /// Whether a result asked for at `asked` answers a fetch at `now`.
  /// One from a later time than now (the clock was set back) is of no known
  /// age, so it is not young.
  [[nodiscard]] constexpr bool answers(CacheUse use, core::Time asked,
                                       core::Time now) const noexcept {
    return (use == CacheUse::read and settled) or
           (now >= asked and now - asked < update_interval);
  }
};

/// What the cache has for a request.
template <class V>
struct Hit {
  Cached<V> cached;
  /// The term it was kept for. That of a later request can say `settled` of a
  /// range whose data were still coming when this was asked for.
  CacheTerm term;
};

class ResultCache {
 public:
  ResultCache(std::size_t max_bytes, std::size_t max_entries)
      : max_bytes_{max_bytes}, max_entries_{max_entries} {}

  /// The entry cached for `request` whose term answers this use at `now`, or
  /// nullopt; a hit becomes the most recently used. O(entries) comparisons, no
  /// copy of a value.
  template <class R, class V>
  [[nodiscard]] std::optional<Hit<V>> find(const R& request, CacheUse use,
                                           core::Time now) {
    const auto it = locate<R, V>(request);
    if (it == entries_.end()) {
      return std::nullopt;
    }
    if (not it->term.answers(use, it->asked, now)) {
      return std::nullopt;
    }
    entries_.splice(entries_.begin(), entries_, it);
    return Hit<V>{.cached = *static_cast<const Cached<V>*>(it->value.get()),
                  .term = it->term};
  }

  /// Caches a result for `term`, in place of one of the same request, unless
  /// that was asked for later: of two equal requests in flight the older can
  /// end last. What is too old at `now` to answer anything goes first, then the
  /// least recently used entries past the bounds. A value larger than the whole
  /// cache is not kept. The trail is stored as a hit reports it.
  template <class R, class V>
  void insert(R request, Cached<V> cached, std::size_t bytes, CacheTerm term,
              core::Time now) {
    if (not keeps(bytes)) {
      return;
    }
    drop_expired(now);
    if (const auto it = locate<R, V>(request); it != entries_.end()) {
      if (it->asked > cached.asked) {
        return;
      }
      bytes_ -= it->bytes;
      entries_.erase(it);
    }
    const core::Time asked = cached.asked;
    cached.trail = as_hit(std::move(cached.trail));
    entries_.push_front(
        Entry{.type = std::type_index{typeid(Key<R, V>)},
              .request = std::make_shared<const R>(std::move(request)),
              .value = std::make_shared<const Cached<V>>(std::move(cached)),
              .bytes = bytes,
              .term = term,
              .asked = asked});
    bytes_ += bytes;
    while (bytes_ > max_bytes_ or entries_.size() > max_entries_) {
      bytes_ -= entries_.back().bytes;
      entries_.pop_back();
    }
  }

  /// Whether a value of `bytes` would be kept: never when the cache is off
  /// (a bound of 0) or the value is larger than the whole cache.
  [[nodiscard]] bool keeps(std::size_t bytes) const noexcept {
    return enabled() and bytes <= max_bytes_;
  }
  /// Whether anything can be kept: neither bound is 0.
  [[nodiscard]] bool enabled() const noexcept {
    return max_entries_ != 0 and max_bytes_ != 0;
  }
  [[nodiscard]] std::size_t max_bytes() const noexcept { return max_bytes_; }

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
    CacheTerm term;
    /// The Cached's, which its type hides.
    core::Time asked;
  };

  void drop_expired(core::Time now) {
    std::erase_if(entries_, [this, now](const Entry& e) {
      const bool expired = not e.term.answers(CacheUse::read, e.asked, now);
      bytes_ -= expired ? e.bytes : 0;
      return expired;
    });
  }

  template <class R, class V>
  [[nodiscard]] std::list<Entry>::iterator locate(const R& request) {
    const std::type_index type{typeid(Key<R, V>)};
    return std::ranges::find_if(entries_, [&](const Entry& e) {
      return e.type == type and
             *static_cast<const R*>(e.request.get()) == request;
    });
  }

  std::size_t max_bytes_;
  std::size_t max_entries_;
  std::size_t bytes_ = 0;
  std::list<Entry> entries_;
};

}  // namespace mov::providers::detail
