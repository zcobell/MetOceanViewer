// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>

namespace mov::view {

/// What an edit of the query did (docs/gui-design.md section 4.7). The
/// app turns the first three into its signals: request_edited into
/// Query::requestEdited (a fetch may be due), display_changed into
/// Query::displayChanged (what is held is shown again, nothing is fetched),
/// choice_changed into the menus' NOTIFY alone. The last two change
/// nothing.
enum class EditEffect : std::uint8_t {
  request_edited,   ///< the range, product, datum or series changed
  display_changed,  ///< the NDBC column shown changed
  /// The choice changed and the request cannot: a CO-OPS datum chosen
  /// while the product takes none, or one that the user makes their own by
  /// picking it where it was the default.
  choice_changed,
  unchanged,    ///< the edit chose what was chosen already
  no_such_row,  ///< the row is not one of the menu's
};

}  // namespace mov::view
