// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "mov/core/ascii.hpp"

namespace mov::core {

/// What comes before a release: "alpha.1", "beta.2", "rc.1".
class PreRelease {
 public:
  /// In the order they are made, which is also the alphabet's, as SemVer
  /// orders them.
  enum class Stage : std::uint8_t { alpha, beta, rc };

  /// The largest number: 9 digits, as in the rest of a version.
  static constexpr int max_number = 999'999'999;

  /// nullopt unless `number` is 1 to max_number.
  [[nodiscard]] static constexpr std::optional<PreRelease> make(
      Stage stage, int number) noexcept {
    if (number < 1 or number > max_number) {
      return std::nullopt;
    }
    return PreRelease{stage, number};
  }

  [[nodiscard]] constexpr Stage stage() const noexcept { return stage_; }
  [[nodiscard]] constexpr int number() const noexcept { return number_; }

  /// By stage, then by number: beta.2 before beta.10.
  friend constexpr auto operator<=>(const PreRelease&,
                                    const PreRelease&) = default;

 private:
  constexpr PreRelease(Stage stage, int number) noexcept
      : stage_{stage}, number_{number} {}

  Stage stage_;
  int number_;
};

/// A version, ordered as SemVer orders versions: "major.minor.patch", or
/// with a pre-release behind it, "5.0.0-beta.1", which comes before 5.0.0.
struct VersionNumber {
  int major_version = 0;
  int minor_version = 0;
  int patch_version = 0;
  /// None: the release itself.
  std::optional<PreRelease> pre_release = std::nullopt;

  /// Whether to tell someone who runs `running` of this version: it is newer,
  /// and not a pre-release unless they run one.
  [[nodiscard]] constexpr bool is_update_for(
      const VersionNumber& running) const noexcept {
    return *this > running and
           (not pre_release.has_value() or running.pre_release.has_value());
  }

  friend constexpr bool operator==(const VersionNumber&,
                                   const VersionNumber&) = default;
  friend constexpr std::strong_ordering operator<=>(
      const VersionNumber& a, const VersionNumber& b) noexcept {
    if (const auto order =
            std::tie(a.major_version, a.minor_version, a.patch_version) <=>
            std::tie(b.major_version, b.minor_version, b.patch_version);
        order != std::strong_ordering::equal) {
      return order;
    }
    if (a.pre_release and b.pre_release) {
      return *a.pre_release <=> *b.pre_release;
    }
    // optional puts none first; here the release comes last.
    return b.pre_release.has_value() <=> a.pre_release.has_value();
  }
};

/// The MetOceanViewer version, as to_string writes it: project(VERSION) of
/// the top-level CMakeLists.txt, and the pre-release a package is built for
/// (MOV_PRERELEASE, cmake/Version.cmake).
[[nodiscard]] std::string_view version() noexcept;

/// The MetOceanViewer version, to compare.
[[nodiscard]] VersionNumber version_number() noexcept;

/// `version` as "major.minor.patch" or "major.minor.patch-stage.number":
/// what parse_version reads back.
[[nodiscard]] std::string to_string(VersionNumber version);

namespace detail {

/// A number of at most 9 decimal digits, without leading zeros, or nullopt.
[[nodiscard]] constexpr std::optional<int> parse_version_component(
    std::string_view text) noexcept {
  if (text.empty() or text.size() > ascii::max_decimal_digits or
      not std::ranges::all_of(text, ascii::is_digit) or
      (text.size() > 1 and text.starts_with('0'))) {
    return std::nullopt;
  }
  return ascii::decode_decimal(text);
}

inline constexpr std::array stages{
    PreRelease::Stage::alpha, PreRelease::Stage::beta, PreRelease::Stage::rc};

/// The stage's name in a version.
[[nodiscard]] constexpr std::string_view stage_name(
    PreRelease::Stage stage) noexcept {
  switch (stage) {
    case PreRelease::Stage::alpha:
      return "alpha";
    case PreRelease::Stage::beta:
      return "beta";
    case PreRelease::Stage::rc:
      return "rc";
  }
  std::unreachable();  // the switch is total
}

/// "beta.1": a stage's name, a dot and a number from 1.
[[nodiscard]] constexpr std::optional<PreRelease> parse_pre_release(
    std::string_view text) noexcept {
  const std::size_t dot = text.find('.');
  if (dot == std::string_view::npos) {
    return std::nullopt;
  }
  const auto stage = std::ranges::find(stages, text.substr(0, dot), stage_name);
  const auto number = parse_version_component(text.substr(dot + 1));
  if (stage == stages.end() or not number) {
    return std::nullopt;
  }
  return PreRelease::make(*stage, *number);
}

/// "major.minor.patch".
[[nodiscard]] constexpr std::optional<VersionNumber> parse_release(
    std::string_view text) noexcept {
  const std::size_t first_dot = text.find('.');
  if (first_dot == std::string_view::npos) {
    return std::nullopt;
  }
  const std::size_t second_dot = text.find('.', first_dot + 1);
  if (second_dot == std::string_view::npos) {
    return std::nullopt;
  }
  const auto major = parse_version_component(text.substr(0, first_dot));
  const auto minor = parse_version_component(
      text.substr(first_dot + 1, second_dot - first_dot - 1));
  const auto patch = parse_version_component(text.substr(second_dot + 1));
  if (not major or not minor or not patch) {
    return std::nullopt;
  }
  return VersionNumber{.major_version = *major,
                       .minor_version = *minor,
                       .patch_version = *patch};
}

}  // namespace detail

/// Parses exactly "major.minor.patch", or that and "-alpha.<n>", "-beta.<n>"
/// or "-rc.<n>" with n from 1 (decimal, no sign, no leading zeros, no
/// whitespace). SemVer's other pre-releases and its build metadata are refused:
/// no release of ours has them.
[[nodiscard]] constexpr std::optional<VersionNumber> parse_version(
    std::string_view text) noexcept {
  const std::size_t dash = text.find('-');
  auto version = detail::parse_release(text.substr(0, dash));
  if (not version or dash == std::string_view::npos) {
    return version;
  }
  version->pre_release = detail::parse_pre_release(text.substr(dash + 1));
  if (not version->pre_release) {
    return std::nullopt;
  }
  return version;
}

}  // namespace mov::core
