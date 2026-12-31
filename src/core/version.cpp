// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/version.hpp"

#include <format>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/build_info.hpp"
#include "mov/core/overloaded.hpp"

namespace mov::core {

namespace {

/// A constant, so a MOV_VERSION that the parser refuses does not compile.
constexpr RunningVersion built = *parse_running_version(build_info::version);

}  // namespace

std::string_view version() noexcept { return build_info::version; }

RunningVersion running_version() noexcept { return built; }

std::string to_string(VersionNumber version) {
  std::string release =
      std::format("{}.{}.{}", version.major_version, version.minor_version,
                  version.patch_version);
  if (not version.pre_release) {
    return release;
  }
  return std::format("{}-{}.{}", release,
                     detail::stage_name(version.pre_release->stage()),
                     version.pre_release->number());
}

std::string to_string(const RunningVersion& running) {
  return std::visit(
      Overloaded{
          [](const VersionNumber& version) { return to_string(version); },
          [](const DevelopmentBuild& build) {
            return std::format("{}-dev{}{}", to_string(build.release()),
                               build.commit ? "+" : "",
                               build.commit ? build.commit->text() : "");
          }},
      running);
}

}  // namespace mov::core
