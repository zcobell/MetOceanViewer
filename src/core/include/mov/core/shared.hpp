// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <memory>
#include <optional>
#include <utility>

namespace mov::core {

/// A value that is shared and not changed: a copy is the same data, and two
/// are equal when their data are. Never null, so there is nothing to ask.
template <class T>
// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions): no moves.
class Shared {
 public:
  explicit Shared(T value)
      : data_{std::make_shared<const T>(std::move(value))} {}
  /// nullopt for null. The pointer may alias what owns the data.
  [[nodiscard]] static std::optional<Shared> of(std::shared_ptr<const T> data) {
    if (data == nullptr) {
      return std::nullopt;
    }
    return Shared{SharedTag{}, std::move(data)};
  }

  // Copies only: a move would leave a null behind.
  Shared(const Shared&) = default;
  Shared& operator=(const Shared&) = default;
  ~Shared() = default;

  [[nodiscard]] const T& operator*() const noexcept { return *data_; }
  [[nodiscard]] const T* operator->() const noexcept { return data_.get(); }
  [[nodiscard]] const std::shared_ptr<const T>& pointer() const& noexcept {
    return data_;
  }

  friend bool operator==(const Shared& a, const Shared& b) {
    return a.data_ == b.data_ or *a.data_ == *b.data_;
  }

 private:
  struct SharedTag {};
  Shared(SharedTag /*tag*/, std::shared_ptr<const T> data)
      : data_{std::move(data)} {}

  std::shared_ptr<const T> data_;
};

}  // namespace mov::core
