// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

// A document as the XML scanner's events, and written back from them: what
// the scanner's tests, its fuzz target and the comparison with Qt's reader
// share.

#include <algorithm>
#include <cstddef>
#include <expected>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/io/detail/xml_scan.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::test {

/// Every event of a text, without the last, Finished.
[[nodiscard]] inline std::expected<std::vector<io::detail::xml::Event>,
                                   io::Error>
xml_events(std::string_view text, const io::ReadContext& ctx = {}) {
  namespace xml = io::detail::xml;
  auto scanner = xml::Scanner::open(text, ctx);
  if (not scanner) {
    return std::unexpected{std::move(scanner).error()};
  }
  std::vector<xml::Event> out;
  while (true) {
    auto event = scanner->next();
    if (not event) {
      return std::unexpected{std::move(event).error()};
    }
    if (std::holds_alternative<xml::Finished>(*event)) {
      return out;
    }
    out.push_back(*std::move(event));
  }
}

/// A value as XML text, in an attribute or between tags: control characters,
/// which can only have come from references, are references again.
[[nodiscard]] inline std::string xml_escaped(std::string_view value) {
  return std::ranges::fold_left(
      value, std::string{}, [](std::string out, char c) {
        if (c == '<' or c == '>' or c == '&' or c == '"' or
            static_cast<unsigned char>(c) < ' ') {
          out += "&#" + std::to_string(static_cast<int>(c)) + ";";
        } else {
          out.push_back(c);
        }
        return out;
      });
}

/// The events as a text: no declaration, comments or indentation.
[[nodiscard]] inline std::string xml_written(
    const std::vector<io::detail::xml::Event>& events) {
  namespace xml = io::detail::xml;
  const auto written = core::Overloaded{
      [](const xml::Start& tag) {
        return std::ranges::fold_left(
                   tag.attributes, "<" + std::string{tag.name},
                   [](std::string out, const xml::Attribute& a) {
                     return std::move(out) + " " + a.name + "=\"" +
                            xml_escaped(a.value) + "\"";
                   }) +
               ">";
      },
      [](const xml::End& end) { return "</" + std::string{end.name} + ">"; },
      [](const xml::Text& text) { return xml_escaped(text.value); },
      [](xml::Finished /*finished*/) { return std::string{}; }};
  return std::ranges::fold_left(
      events, std::string{},
      [&written](std::string out, const xml::Event& event) {
        return std::move(out) + std::visit(written, event);
      });
}

}  // namespace mov::test
