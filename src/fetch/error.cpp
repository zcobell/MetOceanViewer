// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/fetch/error.hpp"

#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/fetch/part.hpp"
#include "mov/io/error.hpp"

namespace mov::fetch {

Error lift_io(io::Error e) {
  return std::visit(
      [](auto&& alternative) -> Error {
        return Error{std::forward<decltype(alternative)>(alternative)};
      },
      std::move(e));
}

namespace {

template <class A, class V>
inline constexpr bool is_alternative = false;
template <class A, class... T>
inline constexpr bool is_alternative<A, std::variant<T...>> =
    (std::is_same_v<A, T> or ...);

}  // namespace

std::optional<io::Error> as_io(const Error& e) {
  return std::visit(
      []<class A>(const A& alternative) -> std::optional<io::Error> {
        if constexpr (is_alternative<A, io::Error>) {
          return io::Error{alternative};
        } else {
          return std::nullopt;
        }
      },
      e);
}

Error lift_merge(MergeError e) {
  return std::visit(
      [](auto&& alternative) -> Error {
        return Error{std::forward<decltype(alternative)>(alternative)};
      },
      std::move(e));
}

std::vector<UnitLabel> lost_units(const Trail& trail) {
  std::vector<UnitLabel> out;
  for (const Warning& w : trail.warnings) {
    const auto* f = std::get_if<FetchWarning>(&w);
    if (f == nullptr) {
      continue;
    }
    std::visit(
        core::Overloaded{[&](const UnitFailed& u) { out.push_back(u.unit); },
                         [&](const ChainStopped& c) { out.push_back(c.unit); },
                         [](const auto&) {}},
        *f);
  }
  return out;
}

}  // namespace mov::fetch
