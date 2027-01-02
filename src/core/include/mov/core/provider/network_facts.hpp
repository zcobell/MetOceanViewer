// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <optional>
#include <string_view>

namespace mov::core {

/// What is true of a network wherever it is shown or written. UTF-8.
struct NetworkFacts {
  /// The text that the agency asks for, or its name where it asks for none.
  std::string_view credit;
  /// "CC BY 4.0"
  std::string_view licence;
  std::string_view licence_url;
  std::string_view home_url;
  /// What a reader of its values must know: "Unverified raw data".
  std::optional<std::string_view> caution;
  friend constexpr bool operator==(const NetworkFacts&,
                                   const NetworkFacts&) = default;
};

}  // namespace mov::core
