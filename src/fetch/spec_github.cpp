// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <expected>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/github.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/read.hpp"
#include "mov/io/wire/github.hpp"

namespace mov::fetch::github {

Release ReleaseSpec::into_part(std::vector<SlotResult<Parsed>> slots) {
  for (auto& slot : slots) {
    if (auto* release = std::get_if<Release>(&slot)) {
      return std::move(*release);
    }
  }
  return Release{};
}

std::expected<io::Read<Release>, Error> ReleaseSpec::merge(
    std::vector<Part> parts) {
  if (parts.empty()) {
    return std::unexpected{Error{NoData{}}};
  }
  return io::Read<Release>{.value = std::move(parts.front()), .warnings = {}};
}

ParseResult<Release> ReleaseSpec::parse(const Target& /*target*/, Body body,
                                        const io::ReadContext& ctx) {
  auto read = io::wire::github::parse_latest_release(body.text, ctx);
  if (not read) {
    return std::unexpected{lift_io(std::move(read).error())};
  }
  return io::Read<SlotResult<Release>>{
      .value = Release{.info = std::move(read->value),
                       .etag = std::string{body.etag}},
      .warnings = std::move(read->warnings)};
}

}  // namespace mov::fetch::github
