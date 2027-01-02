// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/network_tree.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/country.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/type_states.hpp"
#include "mov/view/word_match.hpp"

namespace mov::view {

namespace {

/// "1 network", "3 networks".
[[nodiscard]] std::string counted(std::size_t n, std::string_view one,
                                  std::string_view many) {
  return std::to_string(n) + " " + std::string{n == 1 ? one : many};
}

/// "a", "a and b", "a, b and c".
[[nodiscard]] std::string listed(std::span<const std::string> parts) {
  std::string text;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (i > 0) {
      text += i + 1 == parts.size() ? " and " : ", ";
    }
    text += parts[i];
  }
  return text;
}

/// Where a character of a name ends: in the name, and in its fold.
struct Boundary {
  std::size_t in_name;
  std::size_t in_fold;
};

/// Every character boundary of `name`, the start included, with where it is
/// in `folded` (`name` folded). One the fold does not keep (the fold of the
/// beginning is not the beginning of the fold) is left out.
[[nodiscard]] std::vector<Boundary> boundaries(const std::string& name,
                                               std::string_view folded,
                                               const NetworkTree::Fold& fold) {
  std::vector<Boundary> out{{.in_name = 0, .in_fold = 0}};
  for (std::size_t end = 1; end <= name.size(); ++end) {
    // A UTF-8 continuation byte: inside a character.
    const bool inside = end < name.size() and
                        (static_cast<unsigned char>(name[end]) & 0xC0U) == 0x80;
    if (inside) {
      continue;
    }
    const std::string begins = fold(std::string_view{name}.substr(0, end));
    if (folded.starts_with(begins)) {
      out.push_back({.in_name = end, .in_fold = begins.size()});
    }
  }
  return out;
}

/// `ranges` in order, those that overlap or touch joined.
[[nodiscard]] std::vector<NameRange> merged(std::vector<NameRange> ranges) {
  std::ranges::sort(ranges, {}, &NameRange::start);
  std::vector<NameRange> out;
  for (const NameRange range : ranges) {
    if (out.empty() or range.start > out.back().start + out.back().length) {
      out.push_back(range);
      continue;
    }
    NameRange& last = out.back();
    last.length =
        std::max(last.length, range.start + range.length - last.start);
  }
  return out;
}

/// The words of a folded filter.
[[nodiscard]] std::vector<std::string_view> words_of(std::string_view folded) {
  return core::to_vector(std::views::split(folded, ' ') |
                         std::views::transform([](const auto& part) {
                           return std::string_view{part};
                         }) |
                         std::views::filter([](std::string_view word) {
                           return not word.empty();
                         }));
}

/// Whether `range` has one value of `projection` at most.
template <std::ranges::forward_range R, class Projection>
[[nodiscard]] bool all_same(const R& range, Projection projection) {
  return std::ranges::adjacent_find(range, std::ranges::not_equal_to{},
                                    projection) == std::ranges::end(range);
}

/// The region a network's row is under.
[[nodiscard]] Region region_in_tree(const TreeNetwork& network) {
  return listed_region(network.country);
}

/// Whether the row of `network`, one of `networks`, names its country: where
/// its region's name does not say it, but not in a list of one country.
[[nodiscard]] bool names_country(const NetworkList& networks,
                                 const TreeNetwork& network) {
  return has_several_countries(region_in_tree(network)) and
         not all_same(networks, &TreeNetwork::country);
}

/// The networks' places in the list, in the order their rows show: the home
/// country's first, then its region's, then as network_before has them, equal
/// ones by place.
[[nodiscard]] std::vector<std::size_t> row_order(
    const NetworkList& networks, std::optional<CountryCode> home,
    std::optional<Region> home_region) {
  std::vector<std::size_t> order =
      core::to_vector(std::views::iota(std::size_t{0}, networks.size()));
  std::ranges::stable_sort(order, [&networks](std::size_t a, std::size_t b) {
    return network_before(networks[a], networks[b]);
  });
  const auto others = std::ranges::stable_partition(order, [&](std::size_t n) {
    return home and networks[n].country == Country{*home};
  });
  std::ranges::stable_partition(others, [&](std::size_t n) {
    return region_in_tree(networks[n]) == home_region;
  });
  return order;
}

}  // namespace

NetworkList catalog_networks() {
  const auto types_of = [](core::DataSource source) {
    return core::to_vector(
        catalog_tree_types | std::views::filter([source](core::StationType t) {
          return core::source_of(t) == source;
        }) |
        std::views::transform([](core::StationType t) {
          return TreeType{.token = core::to_token(t), .label = label(t)};
        }));
  };
  return core::to_vector(
      network_table | std::views::transform([&](const NetworkInfo& info) {
        return TreeNetwork{.token = core::to_token(info.source),
                           .name = info.label,
                           .country = info.country,
                           .display_rank = info.display_rank,
                           .types = types_of(info.source)};
      }));
}

ShownTypes ShownTypes::with(std::span<const TypeNumber> types, bool on) const {
  ShownTypes out = *this;
  for (const TypeNumber type : types) {
    if (to_index(type) >= out.on_.size()) {
      out.on_.resize(to_index(type) + 1, false);
    }
    out.on_[to_index(type)] = on;
  }
  return out;
}

ShownTypes catalog_shown(core::TypeSet shown) {
  std::vector<bool> on(catalog_tree_types.size());
  std::ranges::transform(
      catalog_tree_types, on.begin(),
      [shown](core::StationType t) { return shown.contains(t); });
  return ShownTypes{std::move(on)};
}

core::TypeSet catalog_type_set(const ShownTypes& shown) {
  core::TypeSet set;
  for (std::size_t i = 0; i < catalog_tree_types.size(); ++i) {
    if (shown.contains(TypeNumber{i})) {
      set.insert(catalog_tree_types[i]);
    }
  }
  return set;
}

TreeFilter::TreeFilter(std::string typed, std::string folded) {
  if (folded.find_first_not_of(' ') != std::string::npos) {
    typed_ = std::move(typed);
    folded_ = std::move(folded);
  }
}

NetworkTree::NetworkTree(NetworkList networks, std::optional<CountryCode> home,
                         Fold fold)
    : networks_{std::move(networks)},
      home_{home.and_then([](CountryCode code) { return region_of(code); })},
      fold_{std::move(fold)},
      region_level_{not all_same(networks_, region_in_tree)} {
  for (const TreeNetwork& network : networks_) {
    first_type_.push_back(types_);
    types_ += network.types.size();
  }
  std::optional<NodeIndex> region_row;
  // The order keeps a region's networks together.
  for (const std::size_t n : row_order(networks_, home, home_)) {
    const Region region = region_in_tree(networks_[n]);
    if (region_level_ and
        (not region_row or
         node(*region_row) != TreeNode{RegionNode{.region = region}})) {
      region_row = add_row(RegionNode{.region = region},
                           std::string{region_name(region)}, {}, std::nullopt);
    }
    add_network(NetworkPlace{n}, region_row);
  }
}

NetworkTree::RowText NetworkTree::row_text(std::string text) const {
  std::string folded = fold_(text);
  return RowText{.text = std::move(text), .folded = std::move(folded)};
}

NodeIndex NetworkTree::add_row(TreeNode node, std::string name,
                               std::string country,
                               std::optional<NodeIndex> parent) {
  RowText named = row_text(std::move(name));
  RowText of_country = row_text(std::move(country));
  std::string path =
      core::joined(std::array{parent ? at(*parent).folded_path : std::string{},
                              named.folded, of_country.folded},
                   " ");
  nodes_.push_back(Node{.node = node,
                        .name = std::move(named),
                        .country = std::move(of_country),
                        .folded_path = std::move(path),
                        .depth = parent ? at(*parent).depth + 1 : 0,
                        .parent = parent,
                        .types = {}});
  return NodeIndex{nodes_.size() - 1};
}

void NetworkTree::add_network(NetworkPlace place,
                              std::optional<NodeIndex> parent) {
  const TreeNetwork& network = this->network(place);
  const NodeIndex row =
      add_row(NetworkNode{.network = place}, std::string{network.name},
              names_country(networks_, network) ? country_name(network.country)
                                                : std::string{},
              parent);
  for (std::size_t t = 0; t < network.types.size(); ++t) {
    const TypeNumber number{first_type_[to_index(place)] + t};
    const NodeIndex leaf =
        add_row(TypeNode{.network = place, .type = number},
                std::string{network.types[t].label}, {}, row);
    for (std::optional<NodeIndex> up = leaf; up; up = at(*up).parent) {
      nodes_[to_index(*up)].types.push_back(number);
    }
  }
}

std::optional<std::string> NetworkTree::group_key(NodeIndex node) const {
  return std::visit(
      core::Overloaded{
          [](RegionNode r) -> std::optional<std::string> {
            return view::group_key(r.region);
          },
          [this](NetworkNode n) -> std::optional<std::string> {
            return network_group_key(network(n.network).token);
          },
          [](TypeNode) -> std::optional<std::string> { return std::nullopt; }},
      this->node(node));
}

bool NetworkTree::default_open(NodeIndex node) const {
  return std::visit(
      core::Overloaded{[this](RegionNode r) { return r.region == home_; },
                       [](NetworkNode) { return true; },
                       [](TypeNode) { return false; }},
      this->node(node));
}

bool NetworkTree::is_open(NodeIndex node, const GroupStates& groups) const {
  const std::optional<std::string> key = group_key(node);
  if (not key) {
    return false;
  }
  const auto found = groups.find(*key);
  return found != groups.end() ? found->second : default_open(node);
}

TreeFilter NetworkTree::filter(std::string_view typed) const {
  const std::string_view text = core::ascii::trim(typed);
  return TreeFilter{std::string{text}, fold_(text)};
}

bool NetworkTree::matches(const Node& node, const TreeFilter& filter) {
  return matches_words(node.folded_path, filter.folded_) and
         std::ranges::any_of(words_of(filter.folded_),
                             [&node](std::string_view word) {
                               return node.name.folded.contains(word) or
                                      node.country.folded.contains(word);
                             });
}

std::vector<NameRange> NetworkTree::marks(NodeIndex node,
                                          const TreeFilter& filter) const {
  return marks_in(at(node).name, filter);
}

std::vector<NameRange> NetworkTree::country_marks(
    NodeIndex node, const TreeFilter& filter) const {
  return marks_in(at(node).country, filter);
}

std::vector<NameRange> NetworkTree::marks_in(const RowText& label,
                                             const TreeFilter& filter) const {
  std::vector<NameRange> ranges;
  for (const std::string_view word : words_of(filter.folded_)) {
    const std::size_t from = label.folded.find(word);
    if (from == std::string::npos) {
      continue;
    }
    const std::vector<Boundary> ends =
        boundaries(label.text, label.folded, fold_);
    // The characters that hold the word: from the last boundary at or before
    // its start to the last of the first ones at or past its end (an accent
    // of its own folds to nothing, and goes with its letter).
    const auto start =
        std::prev(std::ranges::upper_bound(ends, from, {}, &Boundary::in_fold));
    const auto past = std::ranges::lower_bound(ends, from + word.size(), {},
                                               &Boundary::in_fold);
    if (past == ends.end()) {
      continue;
    }
    const auto end = std::prev(
        std::ranges::upper_bound(ends, past->in_fold, {}, &Boundary::in_fold));
    ranges.push_back(
        {.start = start->in_name, .length = end->in_name - start->in_name});
  }
  return merged(std::move(ranges));
}

Coverage NetworkTree::coverage_of(NodeIndex node,
                                  const ShownTypes& shown) const {
  const std::span<const TypeNumber> types = types_under(node);
  const auto on = std::ranges::count_if(
      types, [&shown](TypeNumber t) { return shown.contains(t); });
  if (on == 0) {
    return Coverage::none;
  }
  return std::cmp_equal(on, types.size()) ? Coverage::all : Coverage::some;
}

std::vector<NodeIndex> NetworkTree::children(NodeIndex node) const {
  return core::to_vector(every_node() |
                         std::views::filter([this, node](NodeIndex i) {
                           return at(i).parent == node;
                         }));
}

bool NetworkTree::draws_any(NodeIndex node, const ShownTypes& shown) const {
  return coverage_of(node, shown) != Coverage::none;
}

// What a row says under its name, so that nothing switched off is out of
// sight behind a collapsed row, and what a screen reader hears of it: the
// caption's facts after the row's state, in the state's words.
NetworkTree::RowWords NetworkTree::words_for(NodeIndex node,
                                             const ShownTypes& shown,
                                             bool expanded) const {
  return std::visit(
      core::Overloaded{
          [&](RegionNode) { return region_words(node, shown, expanded); },
          [&](NetworkNode) { return network_words(node, shown, expanded); },
          // Its switch is in sight.
          [&](TypeNode) {
            return RowWords{
                .caption = {},
                .spoken = draws_any(node, shown) ? "shown" : "hidden"};
          }},
      this->node(node));
}

// With no network on: "Off" and the networks' names, or their countries where
// the region has several. With one network, that is on: its name, until the
// open region shows its row. Else "4 networks · 3 on".
NetworkTree::RowWords NetworkTree::region_words(NodeIndex node,
                                                const ShownTypes& shown,
                                                bool expanded) const {
  const std::vector<NodeIndex> networks = children(node);
  const auto on = std::ranges::count_if(
      networks, [&](NodeIndex child) { return draws_any(child, shown); });
  if (on == 0) {
    std::vector<std::string> names = core::to_vector(
        networks | std::views::transform([this](NodeIndex child) {
          const std::string& country = named_country(child);
          return country.empty() ? name(child) : country;
        }));
    // One country's networks are neighbors.
    const auto repeats = std::ranges::unique(names);
    names.erase(repeats.begin(), repeats.end());
    const std::string listed = core::joined(names, ", ");
    return {.caption = "Off · " + listed, .spoken = "hidden, " + listed};
  }
  const bool all_on = std::cmp_equal(on, networks.size());
  const std::string state = not all_on ? "some networks shown"
                            : coverage_of(node, shown) == Coverage::all
                                ? "shown"
                                : "some types shown";
  if (networks.size() == 1) {
    return expanded ? RowWords{.caption = {}, .spoken = state}
                    : RowWords{.caption = name(networks.front()),
                               .spoken = state + ", " + name(networks.front())};
  }
  const std::string all = counted(networks.size(), "network", "networks");
  return {.caption = all + " · " + std::to_string(on) + " on",
          .spoken = state + ", " +
                    (all_on ? all : std::to_string(on) + " of " + all)};
}

// Collapsed: "Off" with every type off, or the types that are off ("Fixed
// stations off"). Nothing while it is open: their switches are in sight.
NetworkTree::RowWords NetworkTree::network_words(NodeIndex node,
                                                 const ShownTypes& shown,
                                                 bool expanded) const {
  switch (coverage_of(node, shown)) {
    case Coverage::none:
      return {.caption = expanded ? "" : "Off", .spoken = "hidden"};
    case Coverage::all:
      return {.caption = {}, .spoken = "shown"};
    case Coverage::some:
      break;
  }
  if (expanded) {
    return {.caption = {}, .spoken = "some types shown"};
  }
  const std::vector<NodeIndex> types = children(node);
  const std::string off = core::joined(
      types | std::views::filter([&](NodeIndex type) {
        return not draws_any(type, shown);
      }) | std::views::transform([this](NodeIndex type) -> const std::string& {
        return name(type);
      }),
      ", ");
  return {.caption = off + " off",
          .spoken = "some types shown, " + off + " hidden"};
}

NetworkTree::Relevance NetworkTree::relevance_for(
    const TreeFilter& filter) const {
  const std::size_t n = nodes_.size();
  std::vector<bool> match(n);
  std::vector<bool> below(n);  // a descendant matches
  std::vector<bool> above(n);  // an ancestor matches
  for (std::size_t i = 0; i < n; ++i) {
    match[i] = not filter.empty() and matches(nodes_[i], filter);
  }
  // Parents come before their children: one pass each way.
  for (std::size_t i = n; i-- > 0;) {
    if (const auto up = nodes_[i].parent; up and (match[i] or below[i])) {
      below[to_index(*up)] = true;
    }
  }
  for (std::size_t i = 0; i < n; ++i) {
    if (const auto up = nodes_[i].parent) {
      above[i] = match[to_index(*up)] or above[to_index(*up)];
    }
  }
  std::vector<bool> relevant(n);
  for (std::size_t i = 0; i < n; ++i) {
    relevant[i] = filter.empty() or match[i] or below[i] or above[i];
  }
  return {.match = std::move(match), .relevant = std::move(relevant)};
}

std::vector<TreeRow> NetworkTree::rows(const ShownTypes& shown,
                                       const GroupStates& groups,
                                       const TreeFilter& filter) const {
  const Relevance of_filter = relevance_for(filter);
  std::vector<bool> in_list(nodes_.size());
  std::vector<TreeRow> rows;
  for (const NodeIndex i : every_node()) {
    const Node& n = at(i);
    const bool under_open = not n.parent or (in_list[to_index(*n.parent)] and
                                             is_open(*n.parent, groups));
    const bool listed = of_filter.relevant[to_index(i)] and under_open;
    in_list[to_index(i)] = listed;
    if (not listed) {
      continue;
    }
    const bool expandable = not std::holds_alternative<TypeNode>(n.node);
    const bool expanded = expandable and is_open(i, groups);
    RowWords words = words_for(i, shown, expanded);
    rows.push_back(TreeRow{.node = i,
                           .depth = n.depth,
                           .expandable = expandable,
                           .expanded = expanded,
                           .coverage = coverage_of(i, shown),
                           .caption = std::move(words.caption),
                           .spoken = std::move(words.spoken),
                           .matches = of_filter.match[to_index(i)]});
  }
  return rows;
}

GroupStates NetworkTree::opened_for(const TreeFilter& filter,
                                    GroupStates groups) const {
  const Relevance of_filter = relevance_for(filter);
  for (const NodeIndex i : every_node()) {
    if (not of_filter.match[to_index(i)]) {
      continue;
    }
    for (auto up = parent(i); up; up = parent(*up)) {
      groups = with_open(*up, true, std::move(groups));
    }
  }
  return groups;
}

GroupStates NetworkTree::all_closed(GroupStates groups) const {
  for (const NodeIndex i : every_node()) {
    groups = with_open(i, false, std::move(groups));
  }
  return groups;
}

GroupStates NetworkTree::siblings_opened(NodeIndex node,
                                         GroupStates groups) const {
  const std::optional<NodeIndex> up = parent(node);
  for (const NodeIndex i : every_node()) {
    if (parent(i) == up) {
      groups = with_open(i, true, std::move(groups));
    }
  }
  return groups;
}

GroupStates NetworkTree::with_open(NodeIndex node, bool open,
                                   GroupStates groups) const {
  if (const std::optional<std::string> key = group_key(node)) {
    groups.insert_or_assign(*key, open);
  }
  return groups;
}

FilterSummary NetworkTree::summary(const TreeFilter& filter) const {
  const Relevance of_filter = relevance_for(filter);
  FilterSummary out;
  std::vector<bool> network_has_type(networks_.size());
  for (const NodeIndex i : every_node()) {
    if (not of_filter.match[to_index(i)]) {
      continue;
    }
    std::visit(core::Overloaded{[&out](RegionNode) { ++out.regions; },
                                [&out](NetworkNode) { ++out.networks; },
                                [&](TypeNode t) {
                                  ++out.types;
                                  network_has_type[to_index(t.network)] = true;
                                }},
               node(i));
  }
  out.networks_with_types =
      static_cast<std::size_t>(std::ranges::count(network_has_type, true));
  return out;
}

std::string NetworkTree::filter_caption(const TreeFilter& filter) const {
  if (filter.empty()) {
    return {};
  }
  const FilterSummary s = summary(filter);
  if (s.regions == 0 and s.networks == 0 and s.types == 0) {
    return std::string{region_level_ ? "No region, country, network or type"
                                     : "No network or type"} +
           " matches “" + filter.typed() + "”";
  }
  if (s.regions == 0 and s.networks == 0) {
    return counted(s.types, "type", "types") +
           (s.types == 1 ? " matches in " : " match in ") +
           counted(s.networks_with_types, "network", "networks");
  }
  std::vector<std::string> parts;
  if (s.regions > 0) {
    parts.push_back(counted(s.regions, "region", "regions"));
  }
  if (s.networks > 0) {
    parts.push_back(counted(s.networks, "network", "networks"));
  }
  if (s.types > 0) {
    parts.push_back(counted(s.types, "type", "types"));
  }
  const bool one = s.regions + s.networks + s.types == 1;
  return listed(parts) + (one ? " matches" : " match");
}

ShownTypes NetworkTree::start_shown(const ShownTypes& defaults) const {
  if (not region_level_) {
    return defaults;
  }
  const auto at_home = [this](const TreeNetwork& network) {
    return region_in_tree(network) == home_;
  };
  if (std::ranges::none_of(networks_, at_home)) {
    return defaults;
  }
  ShownTypes shown = defaults;
  for (const Node& node : nodes_) {
    if (const auto* const n = std::get_if<NetworkNode>(&node.node);
        n != nullptr and not at_home(network(n->network))) {
      shown = shown.with(node.types, false);
    }
  }
  return shown;
}

ShownTypes NetworkTree::saved_shown(const TypeStates& saved,
                                    const ShownTypes& defaults) const {
  ShownTypes shown = start_shown(defaults);
  for (const Node& node : nodes_) {
    if (const auto* const type = std::get_if<TypeNode>(&node.node)) {
      if (const auto state = saved.find(type_of(*type).token);
          state != saved.end()) {
        shown = shown.with(node.types, state->second);
      }
    }
  }
  return shown;
}

ShownTypes NetworkTree::with_node(const ShownTypes& shown, NodeIndex node,
                                  bool on) const {
  return shown.with(types_under(node), on);
}

}  // namespace mov::view
