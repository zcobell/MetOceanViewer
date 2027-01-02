// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include "mov/view/last_shown.hpp"

#include <algorithm>
#include <cstddef>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/core/to_vector.hpp"
#include "mov/view/network_tree.hpp"

namespace mov::view {

LastShown::LastShown(ShownTypes defaults) : defaults_{std::move(defaults)} {}

void LastShown::follow(const NetworkTree& tree, const ShownTypes& was,
                       const ShownTypes& now) {
  const auto hides = [&](NodeIndex node) {
    return tree.draws_any(node, was) and not tree.draws_any(node, now);
  };
  std::ranges::for_each(
      std::views::iota(std::size_t{0}, tree.size()) |
          std::views::transform([](std::size_t i) { return NodeIndex{i}; }) |
          std::views::filter(hides),
      [&](NodeIndex node) { last_.insert_or_assign(node, was); });
}

ShownTypes LastShown::clicked(const NetworkTree& tree, NodeIndex node,
                              const ShownTypes& shown) const {
  if (tree.draws_any(node, shown)) {
    return tree.with_node(shown, node, false);
  }
  const auto last = last_.find(node);
  const ShownTypes& before = last != last_.end() ? last->second : defaults_;
  const std::vector<TypeNumber> chosen = core::to_vector(
      tree.types_under(node) | std::views::filter([&before](TypeNumber type) {
        return before.contains(type);
      }));
  return chosen.empty() ? tree.with_node(shown, node, true)
                        : shown.with(chosen, true);
}

}  // namespace mov::view
