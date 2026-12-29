// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/version.hpp"

#include <algorithm>
#include <format>
#include <string>

#include "mov/core/build_info.hpp"

namespace mov::core {

namespace {

/// A constant, so a MOV_VERSION that parse_version refuses does not compile.
constexpr VersionNumber built = *parse_version(build_info::version);

[[nodiscard]] std::string_view name_of(PreRelease::Stage stage) {
  return std::ranges::find(detail::stage_names, stage,
                           &detail::StageName::stage)
      ->name;
}

}  // namespace

std::string_view version() noexcept { return build_info::version; }

VersionNumber version_number() noexcept { return built; }

std::string to_string(VersionNumber version) {
  const std::string release =
      std::format("{}.{}.{}", version.major_version, version.minor_version,
                  version.patch_version);
  if (not version.pre_release) {
    return release;
  }
  return std::format("{}-{}.{}", release, name_of(version.pre_release->stage()),
                     version.pre_release->number());
}

}  // namespace mov::core
