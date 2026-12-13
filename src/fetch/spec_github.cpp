// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <expected>
#include <utility>
#include <vector>

#include "mov/core/cancelled.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/github.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/read.hpp"
#include "mov/io/wire/github.hpp"

namespace mov::fetch::github {

std::expected<io::Read<Release>, Error> ReleaseSpec::merge(
    const Request& /*request*/, std::vector<Part> parts,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return std::unexpected{Error{core::Cancelled{}}};
  }
  if (parts.size() != 1) {
    return std::unexpected{Error{NoData{}}};  // one unit: unreachable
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
      .value =
          Release{.info = std::move(read->value), .etag = std::move(body.etag)},
      .warnings = std::move(read->warnings)};
}

}  // namespace mov::fetch::github
