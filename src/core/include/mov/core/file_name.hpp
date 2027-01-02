// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "mov/core/station.hpp"

namespace mov::core {

/// The longest text in_file_name gives.
inline constexpr std::size_t max_id_in_file_name = 96;

/// A station's id as a part of a file name, on any system: each byte but a
/// letter, a digit, `_` and `-` is `~` and its two hexadecimal digits
/// ("SU37/63" is "SU37~2F63"), so two ids give two names. One that would be
/// longer than max_id_in_file_name is cut, and ends with `~` and the FNV-1a
/// hash (32 bits) of the whole id. So does one with letters of both cases:
/// where a file system folds the case, "Ab1" and "aB1" would be one file.
[[nodiscard]] std::string in_file_name(std::string_view id);

/// How the name of a station's file begins: the network's token, '-' and the
/// id ("uk_ea-SU37~2F63").
template <Provider P>
[[nodiscard]] std::string file_stem(const StationId<P>& id) {
  return std::string{to_token(P::source)} + '-' + in_file_name(id.value());
}

}  // namespace mov::core
