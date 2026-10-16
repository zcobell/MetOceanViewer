// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: github::parse_latest_release (docs/providers-design.md
// section 10.4). Laws: no crash, UB or hang; an accepted body's version is
// its tag's (without the leading v) and its page the project's release
// page; a refusal is a ParseError whose line
// lies inside the text.

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/version.hpp"
#include "mov/io/error.hpp"
#include "mov/io/wire/github.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

[[noreturn]] void fail() { std::abort(); }

std::size_t lines(std::string_view text) {
  std::size_t n = 1;
  for (const char c : text) {
    n += c == '\n' ? 1 : 0;
  }
  return n;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string body(data, data + size);
  const auto r = mov::io::wire::github::parse_latest_release(body, {});
  if (r) {
    std::string_view tag = r->value.tag;
    if (tag.starts_with('v') or tag.starts_with('V')) {
      tag.remove_prefix(1);
    }
    if (mov::core::parse_version(tag) != r->value.version or
        not r->value.url.starts_with(
            mov::io::wire::github::release_page_prefix)) {
      fail();
    }
    return 0;
  }
  const auto* p = std::get_if<mov::io::ParseError>(&r.error());
  if (p == nullptr or p->line() < 1 or p->line() > lines(body)) {
    fail();
  }
  return 0;
}
