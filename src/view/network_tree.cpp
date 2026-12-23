// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/network_tree.hpp"

#include <algorithm>
#include <cstddef>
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
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/country.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/network_rows.hpp"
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

/// "a, b, c".
[[nodiscard]] std::string joined(std::span<const std::string> parts) {
  std::string text;
  for (const std::string& part : parts) {
    text += text.empty() ? "" : ", ";
    text += part;
  }
  return text;
}

/// The networks' countries in the tree's order (decision 113): `home`
/// first, then A–Z by name, then International.
[[nodiscard]] std::vector<Country> ordered_countries(
    const NetworkList& networks, std::optional<CountryCode> home) {
  std::vector<Country> countries;
  for (const TreeNetwork& network : networks) {
    if (std::ranges::find(countries, network.country) == countries.end()) {
      countries.push_back(network.country);
    }
  }
  std::ranges::sort(countries, country_before);
  if (home) {
    std::ranges::stable_partition(
        countries, [home](const Country& c) { return c == Country{*home}; });
  }
  return countries;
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
  std::vector<std::string_view> words;
  for (const auto part : std::views::split(folded, ' ')) {
    if (const std::string_view word{part}; not word.empty()) {
      words.push_back(word);
    }
  }
  return words;
}

/// The networks' places in the list, in the order their rows show:
/// by display_rank, then by place.
[[nodiscard]] std::vector<std::size_t> by_rank(const NetworkList& networks) {
  std::vector<std::size_t> order =
      core::to_vector(std::views::iota(std::size_t{0}, networks.size()));
  std::ranges::stable_sort(order, {}, [&networks](std::size_t n) {
    return networks[n].display_rank;
  });
  return order;
}

}  // namespace

NetworkList catalog_networks() {
  NetworkList networks;
  networks.reserve(network_table.size());
  for (const NetworkInfo& info : network_table) {
    TreeNetwork network{.token = core::to_token(info.source),
                        .name = info.label,
                        .country = info.country,
                        .display_rank = info.display_rank,
                        .types = {}};
    for (const core::StationType type : catalog_tree_types) {
      if (core::source_of(type) == info.source) {
        network.types.push_back(
            TreeType{.token = core::to_token(type), .label = label(type)});
      }
    }
    networks.push_back(std::move(network));
  }
  return networks;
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
      set = set | core::TypeSet{catalog_tree_types[i]};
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
    : networks_{std::move(networks)}, home_{home}, fold_{std::move(fold)} {
  for (const TreeNetwork& network : networks_) {
    first_type_.push_back(types_);
    types_ += network.types.size();
  }
  const std::vector<Country> countries = ordered_countries(networks_, home_);
  country_level_ = countries.size() > 1;

  const auto add = [this](TreeNode node, std::string name,
                          std::optional<NodeIndex> parent) {
    std::string folded = fold_(name);
    std::string path = parent ? at(*parent).folded_path + " " + folded : folded;
    nodes_.push_back(Node{.node = node,
                          .name = std::move(name),
                          .folded = std::move(folded),
                          .folded_path = std::move(path),
                          .depth = parent ? at(*parent).depth + 1 : 0,
                          .parent = parent,
                          .types = {}});
    return NodeIndex{nodes_.size() - 1};
  };
  // A network's row and its types' rows; each type number is added to the
  // types under every ancestor.
  const auto add_network = [&](std::size_t n, std::optional<NodeIndex> parent) {
    const TreeNetwork& network = networks_[n];
    const NetworkPlace place{n};
    const NodeIndex row =
        add(NetworkNode{.network = place}, std::string{network.name}, parent);
    for (std::size_t t = 0; t < network.types.size(); ++t) {
      const TypeNumber number{first_type_[n] + t};
      const NodeIndex leaf = add(TypeNode{.network = place, .type = number},
                                 std::string{network.types[t].label}, row);
      for (std::optional<NodeIndex> up = leaf; up; up = at(*up).parent) {
        nodes_[to_index(*up)].types.push_back(number);
      }
    }
  };
  const std::vector<std::size_t> ranked = by_rank(networks_);
  if (not country_level_) {
    for (const std::size_t n : ranked) {
      add_network(n, std::nullopt);
    }
    return;
  }
  for (const Country& country : countries) {
    const NodeIndex row = add(CountryNode{.country = country},
                              country_name(country), std::nullopt);
    for (const std::size_t n : ranked) {
      if (networks_[n].country == country) {
        add_network(n, row);
      }
    }
  }
}

std::vector<NodeIndex> NetworkTree::every_node() const {
  std::vector<NodeIndex> nodes;
  nodes.reserve(nodes_.size());
  for (std::size_t i = 0; i < nodes_.size(); ++i) {
    nodes.push_back(NodeIndex{i});
  }
  return nodes;
}

std::optional<std::string> NetworkTree::group_key(NodeIndex node) const {
  return std::visit(
      core::Overloaded{
          [](const CountryNode& c) -> std::optional<std::string> {
            return view::group_key(c.country);
          },
          [this](NetworkNode n) -> std::optional<std::string> {
            return network_group_key(network(n.network).token);
          },
          [](TypeNode) -> std::optional<std::string> { return std::nullopt; }},
      this->node(node));
}

bool NetworkTree::default_open(NodeIndex node) const {
  return std::visit(core::Overloaded{[this](const CountryNode& c) {
                                       return home_.has_value() and
                                              c.country == Country{*home_};
                                     },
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

bool NetworkTree::matches(const Node& node, const TreeFilter& filter) const {
  return matches_words(node.folded_path, filter.folded_) and
         std::ranges::any_of(words_of(filter.folded_),
                             [&node](std::string_view word) {
                               return node.folded.contains(word);
                             });
}

std::vector<NameRange> NetworkTree::marks(NodeIndex node,
                                          const TreeFilter& filter) const {
  const Node& n = at(node);
  std::vector<NameRange> ranges;
  for (const std::string_view word : words_of(filter.folded_)) {
    const std::size_t from = n.folded.find(word);
    if (from == std::string::npos) {
      continue;
    }
    const std::vector<Boundary> ends = boundaries(n.name, n.folded, fold_);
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
  std::vector<NodeIndex> out = every_node();
  std::erase_if(out, [&](NodeIndex i) { return at(i).parent != node; });
  return out;
}

// What a row says under its name, so that nothing switched off is out of
// sight behind a collapsed row:
// - a country: "4 networks · 3 on"; with none on, "Off · " and its
//   networks' names; with one network, that network's name (after "Off · "
//   when it is off);
// - a collapsed network: "Off" with every type off, else the names of the
//   types that are off and "off" ("Fixed stations off"), else nothing;
// - an open network and a type: nothing (their switches are in sight).
std::string NetworkTree::caption_of(NodeIndex node, const ShownTypes& shown,
                                    bool expanded) const {
  return std::visit(
      core::Overloaded{[&](const CountryNode&) {
                         std::vector<std::string> names;
                         std::size_t on = 0;
                         for (const NodeIndex child : children(node)) {
                           names.push_back(at(child).name);
                           if (coverage_of(child, shown) != Coverage::none) {
                             ++on;
                           }
                         }
                         if (on == 0) {
                           return "Off · " + joined(names);
                         }
                         if (names.size() == 1) {
                           return names.front();
                         }
                         return counted(names.size(), "network", "networks") +
                                " · " + std::to_string(on) + " on";
                       },
                       [&](NetworkNode) {
                         if (expanded) {
                           return std::string{};
                         }
                         switch (coverage_of(node, shown)) {
                           case Coverage::none:
                             return std::string{"Off"};
                           case Coverage::all:
                             return std::string{};
                           case Coverage::some:
                             break;
                         }
                         std::vector<std::string> off;
                         for (const NodeIndex child : children(node)) {
                           const auto& type =
                               std::get<TypeNode>(at(child).node);
                           if (not shown.contains(type.type)) {
                             off.push_back(at(child).name);
                           }
                         }
                         return joined(off) + " off";
                       },
                       [](TypeNode) { return std::string{}; }},
      this->node(node));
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
    rows.push_back(TreeRow{.node = i,
                           .depth = n.depth,
                           .expandable = expandable,
                           .expanded = expanded,
                           .coverage = coverage_of(i, shown),
                           .caption = caption_of(i, shown, expanded),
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
    std::visit(core::Overloaded{[&out](const CountryNode&) { ++out.countries; },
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
  if (s.countries == 0 and s.networks == 0 and s.types == 0) {
    return std::string{country_level_ ? "No country, network or type"
                                      : "No network or type"} +
           " matches “" + filter.typed() + "”";
  }
  if (s.countries == 0 and s.networks == 0) {
    return counted(s.types, "type", "types") +
           (s.types == 1 ? " matches in " : " match in ") +
           counted(s.networks_with_types, "network", "networks");
  }
  std::vector<std::string> parts;
  if (s.countries > 0) {
    parts.push_back(counted(s.countries, "country", "countries"));
  }
  if (s.networks > 0) {
    parts.push_back(counted(s.networks, "network", "networks"));
  }
  if (s.types > 0) {
    parts.push_back(counted(s.types, "type", "types"));
  }
  const bool one = s.countries + s.networks + s.types == 1;
  return listed(parts) + (one ? " matches" : " match");
}

ShownTypes NetworkTree::start_shown(const ShownTypes& defaults) const {
  if (not country_level_ or not home_) {
    return defaults;
  }
  const auto at_home = [home = Country{*home_}](const TreeNetwork& network) {
    return network.country == home;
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

ShownTypes NetworkTree::with_node(const ShownTypes& shown, NodeIndex node,
                                  bool on) const {
  return shown.with(types_under(node), on);
}

}  // namespace mov::view
