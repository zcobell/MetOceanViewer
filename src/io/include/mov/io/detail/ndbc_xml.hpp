// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The shape of activestations.xml, behind ndbc::read_active_stations. Private
// to mov::io (public only because the tests, the fuzz target and the
// QXmlStreamReader reference test include it).

#pragma once

#include <cstddef>
#include <expected>
#include <string_view>
#include <vector>

#include "mov/io/detail/xml_scan.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io::detail::ndbc_xml {

using xml::Attribute;
using xml::max_attributes;

/// A `station` element: the line its `<` is on (1-based) and its
/// attributes in document order.
struct Element {
  std::size_t line;
  std::vector<Attribute> attributes;
  friend bool operator==(const Element&, const Element&) = default;
};

/// What the scanner accepted: the `stations` element's attributes and its
/// `station` children.
struct Document {
  std::vector<Attribute> root;
  std::vector<Element> stations;
  friend bool operator==(const Document&, const Document&) = default;
};

/// What one station costs against ReadLimits::max_elements (CD section 5).
inline constexpr std::size_t elements_per_station = 16;

/// Scans `text` as activestations.xml: XML as xml::Scanner takes it, of a
/// `stations` element that holds only self-closing `station` elements, white
/// space and comments. Everything else fails closed: `corrupt_record` where
/// it starts (a `station` with content: past its start tag). Errors besides
/// the scanner's: `too_large` for more stations than max_elements /
/// elements_per_station.
[[nodiscard]] std::expected<Document, Error> scan(std::string_view text,
                                                  const ReadContext& ctx);

}  // namespace mov::io::detail::ndbc_xml
