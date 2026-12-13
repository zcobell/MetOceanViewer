// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The GitHub latest-release body (docs/providers-design.md sections 4.3 and
// 6.8), read with io's SAX reader.

#include "mov/io/wire/github.hpp"

#include <array>
#include <expected>
#include <string>
#include <string_view>
#include <utility>

#include "mov/core/version.hpp"
#include "mov/io/detail/json.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/wire/origin.hpp"

namespace mov::io::wire::github {

namespace {

namespace json = io::detail::json;

constexpr std::array release_fields{
    json::Field{.name = "tag_name", .keep = &json::leaf},
    json::Field{.name = "html_url", .keep = &json::leaf},
    json::Field{.name = "body", .keep = &json::leaf}};
constexpr json::Keep release_schema{.fields = release_fields};

std::unexpected<Error> bad_member(std::string_view body, std::size_t offset) {
  return std::unexpected{
      Error{json::error_at(ParseErrc::bad_member, body, offset)}};
}

std::string_view without_v(std::string_view tag) {
  if (tag.starts_with('v') or tag.starts_with('V')) {
    tag.remove_prefix(1);
  }
  return tag;
}

}  // namespace

Composed latest_release_target() {
  return Composed{.origin = Origin::github,
                  .path = "/repos/zcobell/MetOceanViewer/releases/latest",
                  .query = {}};
}

std::expected<Read<ReleaseInfo>, Error> parse_latest_release(
    std::string_view body, const ReadContext& ctx) {
  auto parsed = json::parse(body, release_schema, ctx);
  if (not parsed) {
    return std::unexpected{std::move(parsed).error()};
  }
  const json::Value& root = parsed->root;
  if (json::as_object(root) == nullptr) {
    return bad_member(body, root.offset);
  }
  const json::Value* tag = json::member(root, "tag_name");
  const json::Value* url = json::member(root, "html_url");
  const json::Value* notes = json::member(root, "body");
  if (tag == nullptr or url == nullptr) {
    return bad_member(body, root.offset);
  }
  const std::string* tag_text = json::as_string(*tag);
  if (tag_text == nullptr) {
    return bad_member(body, tag->offset);
  }
  const auto version = core::parse_version(without_v(*tag_text));
  if (not version) {
    return bad_member(body, tag->offset);
  }
  const std::string* url_text = json::as_string(*url);
  if (url_text == nullptr or not url_text->starts_with(release_page_prefix)) {
    return bad_member(body, url->offset);
  }
  std::string notes_text;
  if (notes != nullptr and not json::is_null(*notes)) {
    const std::string* text = json::as_string(*notes);
    if (text == nullptr) {
      return bad_member(body, notes->offset);
    }
    notes_text = *text;
  }
  return Read<ReleaseInfo>{.value = ReleaseInfo{.tag = *tag_text,
                                                .version = *version,
                                                .url = *url_text,
                                                .notes = std::move(notes_text)},
                           .warnings = {}};
}

}  // namespace mov::io::wire::github
