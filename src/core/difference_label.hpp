// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <string>
#include <string_view>

namespace mov::core {

/// The label of a difference: "<of> - <less>", with U+2212 as UTF-8 bytes
/// (sources hold no non-ASCII).
[[nodiscard]] inline std::string difference_label(std::string_view of,
                                                  std::string_view less) {
  std::string label{of};
  label += " \xE2\x88\x92 ";
  label += less;
  return label;
}

}  // namespace mov::core
