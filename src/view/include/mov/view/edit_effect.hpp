// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>

namespace mov::view {

/// What an edit of the Query tab did (docs/gui-design.md section 4.7). The
/// app turns the first three into its signals: request_edited into
/// Query::requestEdited (a fetch may be due), display_changed into
/// Query::displayChanged (what is held is shown again, nothing is fetched),
/// choice_changed into the menus' NOTIFY alone. The last three change
/// nothing.
enum class EditEffect : std::uint8_t {
  request_edited,   ///< the range, product, datum or series changed
  display_changed,  ///< the units, zone or NDBC column changed
  /// The choice changed and the request cannot: a CO-OPS datum chosen
  /// while the product takes none.
  choice_changed,
  unchanged,           ///< the edit chose what was chosen already
  no_such_row,         ///< the row is not one of the menu's
  range_does_not_fit,  ///< Custom: the range does not fit at `now`
};

}  // namespace mov::view
