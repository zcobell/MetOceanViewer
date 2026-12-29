// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target for the quantity vocabulary: a text is a registry token,
// or (if it is a legal name) a GenericQuantity, never both, and whichever it
// is, its token() is the text.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

#include "mov/core/quantity.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

[[noreturn]] void fail() { std::abort(); }

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string text(data, data + size);
  const auto registry = mov::core::parse_quantity_token(text);
  const auto generic =
      mov::core::GenericQuantity::parse({.token = text, .standard_name = text});
  if (registry and generic) {
    fail();  // a registry token is never generic
  }
  if (registry) {
    const mov::core::QuantityId id{*registry};
    if (mov::core::token(id) != text) {
      fail();
    }
  }
  if (generic) {
    const mov::core::QuantityId id{*generic};
    // Datum-applicable unless it is one of the listed USGS parameters, or the
    // speed computed from a current's components.
    const bool datum_free =
        text == mov::core::detail::current_speed_token or
        std::ranges::contains(mov::core::detail::datum_free_tokens, text);
    if (mov::core::token(id) != text or generic->standard_name() != text or
        mov::core::datum_applicable(id) == datum_free) {
      fail();
    }
  }
  return 0;
}
