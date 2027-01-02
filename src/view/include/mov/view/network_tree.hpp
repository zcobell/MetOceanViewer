// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/view/country.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/type_states.hpp"

/// The Data panel's "Observation networks" as a tree (docs/gui-design.md
/// section 6.6, decision 113): region › network › type, each region and
/// network a group the user opens and closes, with a filter over the names.
/// Pure: NetworkTree holds the tree's shape, and its rows() are the rows
/// the list shows for the shown types, the open groups and the filter.
namespace mov::view {

/// A node of a NetworkTree: 0 to size() - 1, in row order.
enum class NodeIndex : std::size_t {};
/// A type's place in the numbering NetworkList describes.
enum class TypeNumber : std::size_t {};
/// A network's place in a NetworkList.
enum class NetworkPlace : std::size_t {};

/// The index itself, for the array it indexes.
template <class I>
  requires std::same_as<I, NodeIndex> or std::same_as<I, TypeNumber> or
           std::same_as<I, NetworkPlace>
[[nodiscard]] constexpr std::size_t to_index(I i) noexcept {
  return static_cast<std::size_t>(i);
}

/// How much of a row's types are shown: its eye or switch reads on for
/// `all`, off for `none`, and shows a mixed state for `some`.
enum class Coverage : std::uint8_t { none, some, all };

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
  /// Its place among its country's networks in the Data panel: lower first
  /// (NetworkInfo::display_rank).
  std::size_t display_rank;
  std::vector<TreeType> types;
};

/// The tree's networks. A network's place in the list is its identity (the
/// catalog's: network_of<P>), a NetworkPlace, never shown: the tree orders the
/// rows itself (NetworkTree). The types are numbered across the list, in its
/// order (network 0's types first): ShownTypes and the counts are indexed by
/// that number, a TypeNumber. The app has one list, catalog_networks(); a tree
/// takes any, so that its tests do not hang on the catalog's.
using NetworkList = std::vector<TreeNetwork>;

/// The catalog providers (network_table) with their types in core's type
/// table order.
[[nodiscard]] NetworkList catalog_networks();

/// The station type of each type number of catalog_networks().
inline constexpr auto catalog_tree_types = [] {
  std::array<core::StationType, core::app_station_types.size()> types{};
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
static_assert(std::ranges::all_of(core::app_station_types,
                                  [](core::StationType t) {
                                    return std::ranges::count(
                                               catalog_tree_types, t) == 1;
                                  }),
              "each station type is a row of one network");

/// Which types a tree shows: one flag per type number.
class ShownTypes {
 public:
  ShownTypes() = default;
  /// `on[i]` for type number i.
  explicit ShownTypes(std::vector<bool> on) : on_{std::move(on)} {}

  /// Whether type number `type` is shown; false past the end.
  [[nodiscard]] bool contains(TypeNumber type) const noexcept {
    return to_index(type) < on_.size() and on_[to_index(type)];
  }
  /// These with `types` shown, or hidden. A number past the end extends
  /// the flags.
  [[nodiscard]] ShownTypes with(std::span<const TypeNumber> types,
                                bool on) const;

  friend bool operator==(const ShownTypes&, const ShownTypes&) = default;

 private:
  std::vector<bool> on_;
};

/// The catalog's shown types (core::TypeSet) by catalog_networks()' type
/// numbers, and back.
[[nodiscard]] ShownTypes catalog_shown(core::TypeSet shown);
[[nodiscard]] core::TypeSet catalog_type_set(const ShownTypes& shown);

/// A region's row.
struct RegionNode {
  Region region;
  friend bool operator==(RegionNode, RegionNode) = default;
};
/// A network's row.
struct NetworkNode {
  NetworkPlace network;
  friend bool operator==(NetworkNode, NetworkNode) = default;
};
/// A type's row.
struct TypeNode {
  NetworkPlace network;
  TypeNumber type;
  friend bool operator==(TypeNode, TypeNode) = default;
};
/// One row of the tree. Regions and networks are groups, which open and
/// close; types are leaves.
using TreeNode = std::variant<RegionNode, NetworkNode, TypeNode>;

/// A row the list shows.
struct TreeRow {
  /// The row's place in NetworkTree::size()'s order of every node: fixed
  /// for a tree, so the rows of one tree are always in increasing order of
  /// it, whatever is open or filtered.
  NodeIndex node;
  /// 0 for the top level: regions, or networks without a region level.
  std::size_t depth;
  /// A group, with an open state.
  bool expandable;
  /// An open group.
  bool expanded;
  /// How much of the types under the row are shown: its eye or switch.
  Coverage coverage;
  /// What the row says under its name, or empty.
  std::string caption;
  /// What a screen reader hears of the two: how much is shown ("shown",
  /// "some networks shown", "some types shown" or "hidden"), then what the
  /// caption adds to it, in the same words.
  std::string spoken;
  /// The filter matches the row (NetworkTree::rows).
  bool matches;
  friend bool operator==(const TreeRow&, const TreeRow&) = default;
};

/// A part of a name, in bytes of its UTF-8, on character boundaries.
struct NameRange {
  std::size_t start;
  std::size_t length;
  friend bool operator==(NameRange, NameRange) = default;
};

/// What the user typed to filter a tree, ready to match its names:
/// NetworkTree::filter makes one, folded as the tree's names are. Empty by
/// default, and for a text of spaces only.
class TreeFilter {
 public:
  TreeFilter() = default;

  [[nodiscard]] bool empty() const noexcept { return folded_.empty(); }
  /// The text as typed, without the spaces around it.
  [[nodiscard]] const std::string& typed() const noexcept { return typed_; }

 private:
  friend class NetworkTree;
  TreeFilter(std::string typed, std::string folded);

  std::string typed_;
  /// Words separated by spaces (matches_words); empty when there is none.
  std::string folded_;
};

/// What a filter matched, by kind of row.
struct FilterSummary {
  std::size_t regions = 0;
  std::size_t networks = 0;
  std::size_t types = 0;
  /// The networks that hold a matching type.
  std::size_t networks_with_types = 0;
  friend bool operator==(const FilterSummary&, const FilterSummary&) = default;
};

/// The shape of the Data panel's network tree: every node in the order the
/// rows show them, with its depth, its parent and the types under it.
///
/// The order: the region level exists only once the networks are in two
/// regions or more; until then the networks are the top level. With it: the
/// home region (that of the system locale's country) first, then the others
/// A–Z by name, then International. Within a region, the home country's
/// networks first, then by their country's name; a country's by display_rank
/// (then by their place in the list). It never changes while the app runs.
///
/// A network's row names its country where its region has several
/// (has_several_countries), since an agency's name rarely says it; but not
/// while every network is of one country (names_country).
///
/// A filter is words, each of which must be somewhere on a row's path (its
/// region, network, the country the network's row names, and type), in any
/// order (matches_words): "noaa tide" finds CO-OPS' tide predictions, "norway"
/// Norway's networks. Names and filters are compared after the tree's fold,
/// the one search uses (app::fold_for_search).
class NetworkTree {
 public:
  /// Folds a name or a filter for comparison: case, accents. The fold of a
  /// text's beginning is the beginning of its fold (else marks() marks
  /// nothing).
  using Fold = std::function<std::string(std::string_view)>;

  NetworkTree(NetworkList networks, std::optional<CountryCode> home, Fold fold);

  [[nodiscard]] const NetworkList& networks() const noexcept {
    return networks_;
  }
  /// The number of type numbers.
  [[nodiscard]] std::size_t type_count() const noexcept { return types_; }
  /// Whether the regions are a level of the tree.
  [[nodiscard]] bool has_region_level() const noexcept { return region_level_; }

  /// The number of nodes.
  [[nodiscard]] std::size_t size() const noexcept { return nodes_.size(); }
  [[nodiscard]] const TreeNode& node(NodeIndex node) const {
    return at(node).node;
  }
  /// The node's name: its region's, network's or type's.
  [[nodiscard]] const std::string& name(NodeIndex node) const {
    return at(node).name.text;
  }
  /// The country the node's row names beside its name: a network's, where its
  /// region has several and the networks are not all of one; empty otherwise.
  [[nodiscard]] const std::string& named_country(NodeIndex node) const {
    return at(node).country.text;
  }
  [[nodiscard]] std::size_t depth(NodeIndex node) const {
    return at(node).depth;
  }
  [[nodiscard]] std::optional<NodeIndex> parent(NodeIndex node) const {
    return at(node).parent;
  }
  /// A type node's type.
  [[nodiscard]] const TreeType& type_of(const TypeNode& type) const {
    return network(type.network)
        .types.at(to_index(type.type) - first_type_.at(to_index(type.network)));
  }
  [[nodiscard]] const TreeNetwork& network(NetworkPlace place) const {
    return networks_.at(to_index(place));
  }
  /// The node's children, in row order.
  [[nodiscard]] std::vector<NodeIndex> children(NodeIndex node) const;
  /// The type numbers under the node (its own, for a type): what its eye
  /// or switch is about.
  [[nodiscard]] std::span<const TypeNumber> types_under(NodeIndex node) const {
    return at(node).types;
  }
  /// The group key of a region's or network's node (group_states.hpp);
  /// nullopt for a type's.
  [[nodiscard]] std::optional<std::string> group_key(NodeIndex node) const;
  /// Whether a group is open until the user says otherwise: a network is;
  /// a region is when it is the home country's, so none is without one.
  [[nodiscard]] bool default_open(NodeIndex node) const;
  /// Whether a group is open: `groups`' state for it, else its default.
  /// False for a type.
  [[nodiscard]] bool is_open(NodeIndex node, const GroupStates& groups) const;

  /// `typed` as a filter of this tree.
  [[nodiscard]] TreeFilter filter(std::string_view typed) const;

  /// The rows the list shows, in node order.
  ///
  /// With no filter: each node whose ancestors are all open. With one: only
  /// the nodes that match (every word is on the node's path, and at least
  /// one in its own row, so a network's types do not all match with it),
  /// their ancestors, and their descendants, each again only when its
  /// ancestors are open; opened_for gives the groups that opens. A
  /// collapsed row never hides something switched off without a word:
  /// its caption says it, and its eye shows "some" (the rules are
  /// region_words' and network_words', in network_tree.cpp).
  [[nodiscard]] std::vector<TreeRow> rows(const ShownTypes& shown,
                                          const GroupStates& groups,
                                          const TreeFilter& filter) const;
  /// Where the filter's words are in the node's name, the first place of
  /// each, in order and not overlapping: what the row marks.
  [[nodiscard]] std::vector<NameRange> marks(NodeIndex node,
                                             const TreeFilter& filter) const;
  /// The same in the country the node's row names (named_country).
  [[nodiscard]] std::vector<NameRange> country_marks(
      NodeIndex node, const TreeFilter& filter) const;

  /// `groups` with the ancestors of every node `filter` matches open: what
  /// the list shows while the filter is typed. The groups the user had
  /// open stay so.
  [[nodiscard]] GroupStates opened_for(const TreeFilter& filter,
                                       GroupStates groups) const;
  /// `groups` with every group closed (Collapse all).
  [[nodiscard]] GroupStates all_closed(GroupStates groups) const;
  /// `groups` with `node` and every group beside it (the same parent)
  /// open; a type's node opens nothing.
  [[nodiscard]] GroupStates siblings_opened(NodeIndex node,
                                            GroupStates groups) const;
  /// `groups` with the group `node` open or closed; a type's node changes
  /// nothing.
  [[nodiscard]] GroupStates with_open(NodeIndex node, bool open,
                                      GroupStates groups) const;

  /// What `filter` matches; all zero for an empty one.
  [[nodiscard]] FilterSummary summary(const TreeFilter& filter) const;
  /// The line under the filter field: "8 types match in 7 networks", or
  /// "No network or type matches “xyz”" with the text as typed. Empty for
  /// an empty filter.
  [[nodiscard]] std::string filter_caption(const TreeFilter& filter) const;

  /// The shown types a first run starts with (decision 122): `defaults`, but
  /// with a region level, only the home region's networks'. With no network in
  /// the home region, a home country in no region, or no home, `defaults`.
  [[nodiscard]] ShownTypes start_shown(const ShownTypes& defaults) const;
  /// The shown types a later run starts with: each at its state in `saved`. A
  /// type that `saved` lacks, one that came since, is as on a first run
  /// (start_shown of `defaults`): a network that is new abroad stays off.
  [[nodiscard]] ShownTypes saved_shown(const TypeStates& saved,
                                       const ShownTypes& defaults) const;
  /// Whether the map draws any type under the node: what "on" is in a
  /// caption, and what an eye hides (LastShown).
  [[nodiscard]] bool draws_any(NodeIndex node, const ShownTypes& shown) const;
  /// `shown` with every type under `node` on, or off.
  [[nodiscard]] ShownTypes with_node(const ShownTypes& shown, NodeIndex node,
                                     bool on) const;

 private:
  /// A text of a row, and its fold.
  struct RowText {
    std::string text;
    std::string folded;
  };
  struct Node {
    TreeNode node;
    RowText name;
    /// Empty for none (named_country).
    RowText country;
    /// The folded texts from the top level's row down to this one's,
    /// separated by spaces.
    std::string folded_path;
    std::size_t depth;
    std::optional<NodeIndex> parent;
    std::vector<TypeNumber> types;
  };

  [[nodiscard]] const Node& at(NodeIndex node) const {
    return nodes_.at(to_index(node));
  }
  /// Every node, in row order: a view that allocates nothing.
  [[nodiscard]] auto every_node() const {
    return std::views::iota(std::size_t{0}, nodes_.size()) |
           std::views::transform([](std::size_t i) { return NodeIndex{i}; });
  }
  /// Adds a row at the end, with no types yet.
  NodeIndex add_row(TreeNode node, std::string name, std::string country,
                    std::optional<NodeIndex> parent);
  /// Adds a network's row and its types', and each type to the types under
  /// every row above it.
  void add_network(NetworkPlace place, std::optional<NodeIndex> parent);
  [[nodiscard]] RowText row_text(std::string text) const;

  [[nodiscard]] static bool matches(const Node& node, const TreeFilter& filter);
  [[nodiscard]] std::vector<NameRange> marks_in(const RowText& label,
                                                const TreeFilter& filter) const;
  /// Per node, for `filter`: whether it matches, and whether it belongs in
  /// the rows (it, an ancestor or a descendant matches; every node while
  /// the filter is empty).
  struct Relevance {
    std::vector<bool> match;
    std::vector<bool> relevant;
  };
  [[nodiscard]] Relevance relevance_for(const TreeFilter& filter) const;
  [[nodiscard]] Coverage coverage_of(NodeIndex node,
                                     const ShownTypes& shown) const;
  /// TreeRow's caption and spoken.
  struct RowWords {
    std::string caption;
    std::string spoken;
  };
  [[nodiscard]] RowWords words_for(NodeIndex node, const ShownTypes& shown,
                                   bool expanded) const;
  [[nodiscard]] RowWords region_words(NodeIndex node, const ShownTypes& shown,
                                      bool expanded) const;
  [[nodiscard]] RowWords network_words(NodeIndex node, const ShownTypes& shown,
                                       bool expanded) const;

  NetworkList networks_;
  /// The home region, that of the home country; nullopt for a country in
  /// none, or no home.
  std::optional<Region> home_;
  Fold fold_;
  /// Each network's first type number.
  std::vector<std::size_t> first_type_;
  std::size_t types_ = 0;
  bool region_level_ = false;
  std::vector<Node> nodes_;
};

}  // namespace mov::view
