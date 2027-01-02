// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The update check's one exchange (docs/providers-design.md §6.8): GitHub's
// latest release, asked conditionally with the ETag of the last answer.

#include <expected>
#include <optional>
#include <vector>

#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/wire/github.hpp"
#include "mov/io/wire/origin.hpp"

namespace mov::fetch::github {

/// The check, with the ETag of the last answer (sent as If-None-Match: a
/// 304 then says nothing changed).
struct ReleaseRequest {
  std::optional<EntityTag> etag = std::nullopt;
  friend bool operator==(const ReleaseRequest&,
                         const ReleaseRequest&) = default;
};

/// The one exchange, the unit and its target.
struct ReleaseTarget {
  io::wire::Composed request;
  std::optional<EntityTag> etag;
  friend bool operator==(const ReleaseTarget&, const ReleaseTarget&) = default;
};

/// The latest release and the ETag of the answer, when it had one.
struct Release {
  io::wire::github::ReleaseInfo info;
  std::optional<EntityTag> etag;
  friend bool operator==(const Release&, const Release&) = default;
};

/// GitHub's latest release, one exchange: a FetchSpec and a WireSpec.
struct ReleaseSpec {
  using Request = ReleaseRequest;
  using Unit = ReleaseTarget;
  using Target = ReleaseTarget;
  using Parsed = Release;
  using Part = Release;
  using Value = Release;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time /*now*/) {
    return std::vector<Unit>{
        ReleaseTarget{.request = io::wire::github::latest_release_target(),
                      .etag = request.etag}};
  }
  [[nodiscard]] static std::vector<Target> targets(const Request& /*request*/,
                                                   const Unit& unit) {
    return {unit};
  }
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::github;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& /*unit*/) noexcept {
    return LatestRelease{};
  }
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& /*request*/, const Unit& /*unit*/,
      const UnitOutcome<Parsed>& /*outcome*/) {
    return std::vector<Unit>{};
  }
  [[nodiscard]] static Part into_part(Received<Parsed> received) {
    return std::move(received).into_first();
  }
  [[nodiscard]] static bool has_data(const Part& /*part*/) noexcept {
    return true;
  }
  /// The one part (the plan has one unit, and NoData comes before a merge).
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      const Request& request, std::vector<Part> parts,
      const core::StopToken& stop);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request,
                       .method = Get{.if_none_match = target.etag}};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 Body body,
                                                 const io::ReadContext& ctx);
};
static_assert(WireSpec<ReleaseSpec>);

}  // namespace mov::fetch::github
