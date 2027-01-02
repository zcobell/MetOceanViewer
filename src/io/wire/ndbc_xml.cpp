// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// activestations.xml from the XML scanner's events: a list of stations, and
// nothing that is not one.

#include "mov/io/detail/ndbc_xml.hpp"

#include <cstddef>
#include <expected>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/io/detail/text_position.hpp"
#include "mov/io/detail/xml_scan.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io::detail::ndbc_xml {

namespace {

// Takes the document's events in order.
class Collector {
 public:
  Collector(std::string_view text, std::size_t max_stations)
      : text_{text}, max_stations_{max_stations} {}

  // The error the event is, if it has no place in the list.
  [[nodiscard]] std::optional<Error> take(xml::Event event) {
    return std::visit(
        core::Overloaded{
            [this](xml::Start&& tag) {
              return in_root_ ? station(std::move(tag)) : root(std::move(tag));
            },
            [this](const xml::Text& text) {
              return refused(ParseErrc::corrupt_record, text.offset);
            },
            [](const xml::End& /*end*/) { return std::optional<Error>{}; },
            [](xml::Finished /*finished*/) { return std::optional<Error>{}; }},
        std::move(event));
  }

  [[nodiscard]] Document take_document() && { return std::move(document_); }

 private:
  [[nodiscard]] std::optional<Error> refused(ParseErrc code,
                                             std::size_t offset) const {
    return Error{error_at_offset(code, text_, offset)};
  }

  [[nodiscard]] std::optional<Error> root(xml::Start tag) {
    if (tag.name != "stations") {
      return refused(ParseErrc::corrupt_record, tag.offset);
    }
    document_.root = std::move(tag.attributes);
    in_root_ = true;
    return std::nullopt;
  }

  [[nodiscard]] std::optional<Error> station(xml::Start tag) {
    if (tag.name != "station") {
      return refused(ParseErrc::corrupt_record, tag.offset);
    }
    if (not tag.self_closing) {
      return refused(ParseErrc::corrupt_record, tag.end);
    }
    if (document_.stations.size() >= max_stations_) {
      return refused(ParseErrc::too_large, tag.offset);
    }
    document_.stations.push_back(
        {.line = tag.line, .attributes = std::move(tag.attributes)});
    return std::nullopt;
  }

  std::string_view text_;
  std::size_t max_stations_;
  bool in_root_ = false;
  Document document_{};
};

}  // namespace

std::expected<Document, Error> scan(std::string_view text,
                                    const ReadContext& ctx) {
  auto scanner = xml::Scanner::open(text, ctx);
  if (not scanner) {
    return std::unexpected{std::move(scanner).error()};
  }
  Collector stations{text, ctx.limits.max_elements / elements_per_station};
  while (true) {
    auto event = scanner->next();
    if (not event) {
      return std::unexpected{std::move(event).error()};
    }
    const bool finished = std::holds_alternative<xml::Finished>(*event);
    if (auto error = stations.take(*std::move(event))) {
      return std::unexpected{*std::move(error)};
    }
    if (finished) {
      return std::move(stations).take_document();
    }
  }
}

}  // namespace mov::io::detail::ndbc_xml
