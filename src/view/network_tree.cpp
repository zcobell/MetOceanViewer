// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/network_tree.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/country.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/network_rows.hpp"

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
  // Home 0, the other countries 1, International 2; then by name.
  const auto rank = [home](const Country& c) {
    if (std::holds_alternative<International>(c)) {
      return 2;
    }
    return home and std::get<CountryCode>(c) == *home ? 0 : 1;
  };
  std::ranges::sort(countries, [&rank](const Country& a, const Country& b) {
    const int ra = rank(a);
    const int rb = rank(b);
    return ra != rb ? ra < rb : country_name(a) < country_name(b);
  });
  return countries;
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
    for (const core::StationTypeInfo& row : core::station_type_table) {
      if (row.source == info.source) {
        network.types.push_back(
            TreeType{.token = row.token, .label = label(row.type)});
      }
    }
    networks.push_back(std::move(network));
  }
  return networks;
}

ShownTypes ShownTypes::with(std::span<const std::size_t> types, bool on) const {
  ShownTypes out = *this;
  for (const std::size_t type : types) {
    if (type >= out.on_.size()) {
      out.on_.resize(type + 1, false);
    }
    out.on_[type] = on;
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
    if (shown.contains(i)) {
      set = set | core::TypeSet{catalog_tree_types[i]};
    }
  }
  return set;
}

NetworkTree::NetworkTree(NetworkList networks, std::optional<CountryCode> home,
                         const Fold& fold)
    : networks_{std::move(networks)}, home_{home} {
  for (const TreeNetwork& network : networks_) {
    first_type_.push_back(types_);
    types_ += network.types.size();
  }
  const std::vector<Country> countries = ordered_countries(networks_, home_);
  country_level_ = countries.size() > 1;

  const auto add = [this, &fold](TreeNode node, std::string name,
                                 std::size_t depth,
                                 std::optional<std::size_t> parent) {
    std::string folded = fold(name);
    nodes_.push_back(Node{.node = node,
                          .name = std::move(name),
                          .folded = std::move(folded),
                          .depth = depth,
                          .parent = parent,
                          .types = {}});
    return nodes_.size() - 1;
  };
  // A network's row and its types' rows; each type number is added to the
  // types under every ancestor.
  const auto add_network = [&](std::size_t n,
                               std::optional<std::size_t> parent) {
    const TreeNetwork& network = networks_[n];
    const std::size_t depth = parent ? 1 : 0;
    const std::size_t at = add(NetworkNode{.network = n},
                               std::string{network.name}, depth, parent);
    for (std::size_t t = 0; t < network.types.size(); ++t) {
      const std::size_t number = first_type_[n] + t;
      const std::size_t leaf =
          add(TypeNode{.network = n, .type = number},
              std::string{network.types[t].label}, depth + 1, at);
      for (std::optional<std::size_t> up = leaf; up; up = nodes_[*up].parent) {
        nodes_[*up].types.push_back(number);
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
    const std::size_t at = add(CountryNode{.country = country},
                               country_name(country), 0, std::nullopt);
    for (const std::size_t n : ranked) {
      if (networks_[n].country == country) {
        add_network(n, at);
      }
    }
  }
}

std::optional<std::string> NetworkTree::group_key(std::size_t node) const {
  return std::visit(
      core::Overloaded{
          [](const CountryNode& c) -> std::optional<std::string> {
            return std::visit(
                core::Overloaded{[](const CountryCode& code) {
                                   return "country:" + std::string{code.view()};
                                 },
                                 [](International) {
                                   return std::string{"country:international"};
                                 }},
                c.country);
          },
          [this](NetworkNode n) -> std::optional<std::string> {
            return "network:" + std::string{networks_[n.network].token};
          },
          [](TypeNode) -> std::optional<std::string> { return std::nullopt; }},
      this->node(node));
}

bool NetworkTree::default_open(std::size_t node) const {
  return std::visit(core::Overloaded{[this](const CountryNode& c) {
                                       return home_.has_value() and
                                              c.country == Country{*home_};
                                     },
                                     [](NetworkNode) { return true; },
                                     [](TypeNode) { return false; }},
                    this->node(node));
}

bool NetworkTree::is_open(std::size_t node, const GroupStates& groups) const {
  const std::optional<std::string> key = group_key(node);
  if (not key) {
    return false;
  }
  const auto found = groups.find(*key);
  return found != groups.end() ? found->second : default_open(node);
}

bool NetworkTree::matches(std::size_t node, std::string_view filter) const {
  return not filter.empty() and
         nodes_[node].folded.find(filter) != std::string::npos;
}

Coverage NetworkTree::coverage_of(std::size_t node,
                                  const ShownTypes& shown) const {
  const std::span<const std::size_t> types = types_under(node);
  const auto on = std::ranges::count_if(
      types, [&shown](std::size_t t) { return shown.contains(t); });
  if (on == 0) {
    return Coverage::none;
  }
  return std::cmp_equal(on, types.size()) ? Coverage::all : Coverage::some;
}

std::vector<std::size_t> NetworkTree::children(std::size_t node) const {
  std::vector<std::size_t> out;
  for (std::size_t i = node + 1; i < nodes_.size(); ++i) {
    if (nodes_[i].parent == node) {
      out.push_back(i);
    }
  }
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
std::string NetworkTree::caption_of(std::size_t node, const ShownTypes& shown,
                                    bool expanded) const {
  return std::visit(
      core::Overloaded{[&](const CountryNode&) {
                         std::vector<std::string> names;
                         std::size_t on = 0;
                         for (const std::size_t child : children(node)) {
                           names.push_back(nodes_[child].name);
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
                         for (const std::size_t child : children(node)) {
                           const auto& type =
                               std::get<TypeNode>(nodes_[child].node);
                           if (not shown.contains(type.type)) {
                             off.push_back(nodes_[child].name);
                           }
                         }
                         return joined(off) + " off";
                       },
                       [](TypeNode) { return std::string{}; }},
      nodes_[node].node);
}

NetworkTree::FilterMarks NetworkTree::marks_for(std::string_view filter) const {
  const std::size_t n = nodes_.size();
  std::vector<bool> match(n);
  std::vector<bool> below(n);  // a descendant matches
  std::vector<bool> above(n);  // an ancestor matches
  for (std::size_t i = 0; i < n; ++i) {
    match[i] = matches(i, filter);
  }
  // Parents come before their children: one pass each way.
  for (std::size_t i = n; i-- > 0;) {
    if (const auto up = nodes_[i].parent; up and (match[i] or below[i])) {
      below[*up] = true;
    }
  }
  for (std::size_t i = 0; i < n; ++i) {
    if (const auto up = nodes_[i].parent) {
      above[i] = match[*up] or above[*up];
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
                                       std::string_view filter) const {
  const FilterMarks marks = marks_for(filter);
  std::vector<bool> in_list(nodes_.size());
  std::vector<TreeRow> rows;
  for (std::size_t i = 0; i < nodes_.size(); ++i) {
    const auto up = nodes_[i].parent;
    const bool under_open = not up or (in_list[*up] and is_open(*up, groups));
    in_list[i] = marks.relevant[i] and under_open;
    if (not in_list[i]) {
      continue;
    }
    const bool expandable = not std::holds_alternative<TypeNode>(node(i));
    const bool expanded = expandable and is_open(i, groups);
    rows.push_back(TreeRow{.node = i,
                           .depth = nodes_[i].depth,
                           .expandable = expandable,
                           .expanded = expanded,
                           .coverage = coverage_of(i, shown),
                           .caption = caption_of(i, shown, expanded),
                           .matches = marks.match[i]});
  }
  return rows;
}

GroupStates NetworkTree::opened_for(std::string_view filter,
                                    GroupStates groups) const {
  for (std::size_t i = 0; i < nodes_.size(); ++i) {
    if (not matches(i, filter)) {
      continue;
    }
    for (auto up = nodes_[i].parent; up; up = nodes_[*up].parent) {
      groups = with_open(*up, true, std::move(groups));
    }
  }
  return groups;
}

GroupStates NetworkTree::all_closed(GroupStates groups) const {
  for (std::size_t i = 0; i < nodes_.size(); ++i) {
    groups = with_open(i, false, std::move(groups));
  }
  return groups;
}

GroupStates NetworkTree::siblings_opened(std::size_t node,
                                         GroupStates groups) const {
  const std::optional<std::size_t> up = parent(node);
  for (std::size_t i = 0; i < nodes_.size(); ++i) {
    if (nodes_[i].parent == up) {
      groups = with_open(i, true, std::move(groups));
    }
  }
  return groups;
}

GroupStates NetworkTree::with_open(std::size_t node, bool open,
                                   GroupStates groups) const {
  if (const std::optional<std::string> key = group_key(node)) {
    groups.insert_or_assign(*key, open);
  }
  return groups;
}

FilterSummary NetworkTree::summary(std::string_view filter) const {
  FilterSummary out;
  std::vector<bool> network_has_type(networks_.size());
  for (std::size_t i = 0; i < nodes_.size(); ++i) {
    if (not matches(i, filter)) {
      continue;
    }
    std::visit(core::Overloaded{[&out](const CountryNode&) { ++out.countries; },
                                [&out](NetworkNode) { ++out.networks; },
                                [&](TypeNode t) {
                                  ++out.types;
                                  network_has_type[t.network] = true;
                                }},
               nodes_[i].node);
  }
  out.networks_with_types =
      static_cast<std::size_t>(std::ranges::count(network_has_type, true));
  return out;
}

std::string NetworkTree::filter_caption(std::string_view filter,
                                        std::string_view typed) const {
  if (filter.empty()) {
    return {};
  }
  const FilterSummary s = summary(filter);
  if (s.countries == 0 and s.networks == 0 and s.types == 0) {
    return std::string{country_level_ ? "No country, network or type"
                                      : "No network or type"} +
           " matches “" + std::string{typed} + "”";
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
  const auto at_home = [this](const TreeNetwork& network) {
    return network.country == Country{*home_};
  };
  if (std::ranges::none_of(networks_, at_home)) {
    return defaults;
  }
  ShownTypes shown = defaults;
  for (const Node& node : nodes_) {
    if (const auto* const n = std::get_if<NetworkNode>(&node.node);
        n != nullptr and not at_home(networks_[n->network])) {
      shown = shown.with(node.types, false);
    }
  }
  return shown;
}

ShownTypes NetworkTree::with_node(const ShownTypes& shown, std::size_t node,
                                  bool on) const {
  return shown.with(types_under(node), on);
}

}  // namespace mov::view
