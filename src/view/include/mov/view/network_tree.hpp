// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/provider/station_type.hpp"
#include "mov/view/country.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/network_rows.hpp"

/// The Data tab's "Observation networks" as a tree (docs/gui-design.md
/// section 6.6, decision 113): country › network › type, each country and
/// network a group the user opens and closes, with a filter over the names.
/// Pure: NetworkTree holds the tree's shape, and its rows() are the rows
/// the list shows for the shown types, the open groups and the filter.
namespace mov::view {

/// A type row: one of a network's station types.
struct TreeType {
  /// Its token (core::to_token).
  std::string_view token;
  std::string_view label;
};

/// A network as the tree shows it.
struct TreeNetwork {
  /// The provider's token: its color and glyph (Tokens.sourceStyles) and
  /// its group's key.
  std::string_view token;
  std::string_view name;
  Country country;
  /// Its place among its country's networks in the Data tab: lower first
  /// (NetworkInfo::display_rank).
  std::size_t display_rank;
  std::vector<TreeType> types;
};

/// The tree's networks. A network's place in the list is its identity (the
/// catalog's: network_of<P>), never shown: the tree orders the rows itself
/// (NetworkTree). The types are numbered across the list, in its order
/// (network 0's types first): ShownTypes and the counts are indexed by that
/// number, a "type number".
using NetworkList = std::vector<TreeNetwork>;

/// The catalog providers (network_table) with their types in core's type
/// table order.
[[nodiscard]] NetworkList catalog_networks();

/// The station type of each type number of catalog_networks().
inline constexpr auto catalog_tree_types = [] {
  std::array<core::StationType, core::every_station_type.size()> types{};
  std::size_t i = 0;
  for (const NetworkInfo& network : network_table) {
    for (const core::StationTypeInfo& row : core::station_type_table) {
      if (row.source == network.source) {
        types.at(i++) = row.type;
      }
    }
  }
  return types;
}();

/// Which types a tree shows: one flag per type number.
class ShownTypes {
 public:
  ShownTypes() = default;
  /// `on[i]` for type number i.
  explicit ShownTypes(std::vector<bool> on) : on_{std::move(on)} {}

  /// Whether type number `type` is shown; false past the end.
  [[nodiscard]] bool contains(std::size_t type) const noexcept {
    return type < on_.size() and on_[type];
  }
  /// These with `types` shown, or hidden. A number past the end extends
  /// the flags.
  [[nodiscard]] ShownTypes with(std::span<const std::size_t> types,
                                bool on) const;

  friend bool operator==(const ShownTypes&, const ShownTypes&) = default;

 private:
  std::vector<bool> on_;
};

/// The catalog's shown types (core::TypeSet) by catalog_networks()' type
/// numbers, and back.
[[nodiscard]] ShownTypes catalog_shown(core::TypeSet shown);
[[nodiscard]] core::TypeSet catalog_type_set(const ShownTypes& shown);

/// A country's row.
struct CountryNode {
  Country country;
  friend bool operator==(const CountryNode&, const CountryNode&) = default;
};
/// A network's row: its place in the NetworkList.
struct NetworkNode {
  std::size_t network;
  friend bool operator==(NetworkNode, NetworkNode) = default;
};
/// A type's row: its network's place and its type number.
struct TypeNode {
  std::size_t network;
  std::size_t type;
  friend bool operator==(TypeNode, TypeNode) = default;
};
/// One row of the tree. Countries and networks are groups, which open and
/// close; types are leaves.
using TreeNode = std::variant<CountryNode, NetworkNode, TypeNode>;

/// A row the list shows.
struct TreeRow {
  /// The row's place in NetworkTree::size()'s order of every node: fixed
  /// for a tree, so the rows of one tree are always in increasing order of
  /// it, whatever is open or filtered.
  std::size_t node;
  /// 0 for the top level: countries, or networks without a country level.
  std::size_t depth;
  /// A group, with an open state.
  bool expandable;
  /// An open group.
  bool expanded;
  /// How much of the types under the row are shown: its eye or switch.
  Coverage coverage;
  /// What the row says under its name, or empty (caption_of).
  std::string caption;
  /// The filter matches the row's own name.
  bool matches;
  friend bool operator==(const TreeRow&, const TreeRow&) = default;
};

/// What a filter matched, by kind of row.
struct FilterSummary {
  std::size_t countries = 0;
  std::size_t networks = 0;
  std::size_t types = 0;
  /// The networks that hold a matching type.
  std::size_t networks_with_types = 0;
  friend bool operator==(const FilterSummary&, const FilterSummary&) = default;
};

/// The shape of the Data tab's network tree: every node in the order the
/// rows show them, with its depth, its parent and the types under it.
///
/// The order (decision 113): the country level exists only once the
/// networks are in two countries or more; until then the networks are the
/// top level. With it: the home country (the system locale's) first, then
/// the others A–Z by name, then International. Within a country, networks
/// by display_rank (then by their place in the list). It never changes
/// while the app runs.
///
/// Names match a filter after the caller's fold, the one search uses
/// (app::fold_for_search): the filter given to rows() must be folded alike.
class NetworkTree {
 public:
  /// Folds a name as the filter is folded.
  using Fold = std::function<std::string(std::string_view)>;

  NetworkTree(NetworkList networks, std::optional<CountryCode> home,
              const Fold& fold);

  [[nodiscard]] const NetworkList& networks() const noexcept {
    return networks_;
  }
  /// The number of type numbers.
  [[nodiscard]] std::size_t type_count() const noexcept { return types_; }
  /// Whether the countries are a level of the tree.
  [[nodiscard]] bool has_country_level() const noexcept {
    return country_level_;
  }

  /// The number of nodes; nodes are numbered 0 to size() - 1 in row order.
  [[nodiscard]] std::size_t size() const noexcept { return nodes_.size(); }
  [[nodiscard]] const TreeNode& node(std::size_t node) const {
    return nodes_.at(node).node;
  }
  /// The node's name: its country's, network's or type's.
  [[nodiscard]] const std::string& name(std::size_t node) const {
    return nodes_.at(node).name;
  }
  [[nodiscard]] std::size_t depth(std::size_t node) const {
    return nodes_.at(node).depth;
  }
  [[nodiscard]] std::optional<std::size_t> parent(std::size_t node) const {
    return nodes_.at(node).parent;
  }
  /// A type node's type.
  [[nodiscard]] const TreeType& type_of(const TypeNode& type) const {
    return networks_.at(type.network)
        .types.at(type.type - first_type_.at(type.network));
  }
  /// The node's children, in row order.
  [[nodiscard]] std::vector<std::size_t> children(std::size_t node) const;
  /// The type numbers under the node (its own, for a type): what its eye
  /// or switch shows and hides.
  [[nodiscard]] std::span<const std::size_t> types_under(
      std::size_t node) const {
    return nodes_.at(node).types;
  }
  /// The group key of a country's or network's node (group_states.hpp);
  /// nullopt for a type's.
  [[nodiscard]] std::optional<std::string> group_key(std::size_t node) const;
  /// Whether a group is open until the user says otherwise: a network is;
  /// a country is when it is the home country (decision 113).
  [[nodiscard]] bool default_open(std::size_t node) const;
  /// Whether a group is open: `groups`' state for it, else its default.
  /// False for a type.
  [[nodiscard]] bool is_open(std::size_t node, const GroupStates& groups) const;

  /// The rows the list shows, in node order.
  ///
  /// With no filter: each node whose ancestors are all open. With a folded
  /// filter: only the nodes whose own name contains it (they "match"),
  /// their ancestors, and their descendants, each again only when its
  /// ancestors are open; opened_for gives the groups that opens. A
  /// collapsed row never hides something switched off without a word:
  /// its caption says it, and its eye shows "some" (caption rules in
  /// network_tree.cpp's caption_of).
  [[nodiscard]] std::vector<TreeRow> rows(const ShownTypes& shown,
                                          const GroupStates& groups,
                                          std::string_view filter) const;

  /// `groups` with the ancestors of every node `filter` matches open: what
  /// the list shows while the filter is typed. The groups the user had
  /// open stay so.
  [[nodiscard]] GroupStates opened_for(std::string_view filter,
                                       GroupStates groups) const;
  /// `groups` with every group closed (Collapse all).
  [[nodiscard]] GroupStates all_closed(GroupStates groups) const;
  /// `groups` with `node` and every group beside it (the same parent)
  /// open; a type's node opens nothing.
  [[nodiscard]] GroupStates siblings_opened(std::size_t node,
                                            GroupStates groups) const;
  /// `groups` with the group `node` open or closed; a type's node changes
  /// nothing.
  [[nodiscard]] GroupStates with_open(std::size_t node, bool open,
                                      GroupStates groups) const;

  /// What a folded filter matches; all zero for an empty one.
  [[nodiscard]] FilterSummary summary(std::string_view filter) const;
  /// The line under the filter field: "8 types match in 7 networks", or
  /// "No network or type matches “xyz”" with `typed` as the user typed
  /// it. Empty for an empty filter.
  [[nodiscard]] std::string filter_caption(std::string_view filter,
                                           std::string_view typed) const;

  /// The shown types a session starts with: `defaults`, but with a country
  /// level, only the home country's networks' (decision 113: the locale's
  /// country's networks are on). With no network in the home country, or
  /// no home, `defaults`.
  [[nodiscard]] ShownTypes start_shown(const ShownTypes& defaults) const;
  /// `shown` after the user flips the eye or switch of `node` to `on`:
  /// every type under it on, or off.
  [[nodiscard]] ShownTypes with_node(const ShownTypes& shown, std::size_t node,
                                     bool on) const;

 private:
  struct Node {
    TreeNode node;
    std::string name;
    std::string folded;
    std::size_t depth;
    std::optional<std::size_t> parent;
    std::vector<std::size_t> types;
  };

  [[nodiscard]] bool matches(std::size_t node, std::string_view filter) const;
  /// Per node, for `filter`: whether it matches, and whether it belongs in
  /// the rows (it, an ancestor or a descendant matches; every node while
  /// the filter is empty).
  struct FilterMarks {
    std::vector<bool> match;
    std::vector<bool> relevant;
  };
  [[nodiscard]] FilterMarks marks_for(std::string_view filter) const;
  [[nodiscard]] Coverage coverage_of(std::size_t node,
                                     const ShownTypes& shown) const;
  [[nodiscard]] std::string caption_of(std::size_t node,
                                       const ShownTypes& shown,
                                       bool expanded) const;

  NetworkList networks_;
  std::optional<CountryCode> home_;
  /// Each network's first type number.
  std::vector<std::size_t> first_type_;
  std::size_t types_ = 0;
  bool country_level_ = false;
  std::vector<Node> nodes_;
};

}  // namespace mov::view
