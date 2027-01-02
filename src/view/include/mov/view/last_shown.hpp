// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <map>

#include "mov/view/network_tree.hpp"

/// What a click on an eye or a switch of the Data panel's network tree does.
namespace mov::view {

/// What each node of a tree last showed, so that hiding a region or a network
/// and showing it again gives back what the user had chosen in it. Kept for
/// the run of the app, not saved.
///
/// The one rule, for a region, a network and a type: a click on a node that
/// draws anything hides it. A click on a hidden one shows what it showed
/// before it was hidden, whichever click hid it; else its types that are on by
/// default; else all of them.
class LastShown {
 public:
  /// `defaults`: the types that are on by default, in every region.
  explicit LastShown(ShownTypes defaults);

  /// The types shown in `tree` change from `was` to `now`: remembers what each
  /// node that this hides showed.
  void follow(const NetworkTree& tree, const ShownTypes& was,
              const ShownTypes& now);
  /// `shown` after a click on the eye or the switch of `node`.
  [[nodiscard]] ShownTypes clicked(const NetworkTree& tree, NodeIndex node,
                                   const ShownTypes& shown) const;

 private:
  ShownTypes defaults_;
  /// The types shown when the node was last hidden, the whole tree's.
  std::map<NodeIndex, ShownTypes> last_;
};

}  // namespace mov::view
