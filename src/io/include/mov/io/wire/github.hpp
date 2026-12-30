// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <expected>
#include <string>
#include <string_view>

#include "mov/core/version.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/wire/origin.hpp"

/// The GitHub REST API's latest release of the project, for the update check
/// (docs/providers-design.md sections 4.3 and 6.8). The fact is pinned by the
/// body recorded in tests/fixtures/io/github/ (provenance.txt).
namespace mov::io::wire::github {

/// `/repos/zcobell/MetOceanViewer/releases/latest` on Origin::github, no
/// query.
[[nodiscard]] Composed latest_release_target();

/// What every release page of the project starts with: html_url must, so
/// the UI never links elsewhere from a server's answer.
inline constexpr std::string_view release_page_prefix =
    "https://github.com/zcobell/MetOceanViewer/releases/";

/// The latest published release. GitHub's `releases/latest` names neither a
/// draft nor what is marked as a pre-release. The mark is set by hand, so who
/// is told of a version that is one is not left to it
/// (core::VersionNumber::is_update_for).
struct ReleaseInfo {
  /// `tag_name` as written ("v4.5.1").
  std::string tag;
  /// The tag without its leading `v`, through core::parse_version (B23: one
  /// version order, core's).
  core::VersionNumber version;
  /// `html_url`, the release page.
  std::string url;
  /// `body`, the release notes as raw server text ("" when null): the UI
  /// shows them as plain text only (B23).
  std::string notes;
  friend bool operator==(const ReleaseInfo&, const ReleaseInfo&) = default;
};

/// Reads a `releases/latest` body: an object whose `tag_name` is a string
/// that core::parse_version reads without one leading `v` or `V`; `html_url` a
/// string that starts with release_page_prefix; `body` a string or null.
/// Other members are skipped unread.
/// Errors: as every JSON reader of io (empty_input, not_json, too_large,
/// Cancelled); `bad_member` for a member missing, of the wrong JSON type, or
/// repeated, and for a tag that is no version (at the tag).
[[nodiscard]] std::expected<Read<ReleaseInfo>, Error> parse_latest_release(
    std::string_view body, const ReadContext& ctx);

}  // namespace mov::io::wire::github
