// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: file_stem of a project station with any id and name must
// never crash, and is a legal file name whatever they hold:
//  - it starts with "project" and is at most 160 bytes of valid UTF-8, so
//    the days and the extension fit;
//  - it has no separator, control or other character a file system refuses,
//    none that a reader cannot see, and does not end in a space or a dot;
//  - a name that says all it said before is written as it was.
// The same of layer_file_name, but that its name loses what was changed.
// The input is the id, a NUL, and the name; bytes that are not UTF-8 are
// taken as Latin-1, so that every input is a station.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "mov/core/geo.hpp"
#include "mov/core/station.hpp"
#include "mov/core/utf8.hpp"
#include "mov/view/export.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

namespace core = mov::core;
namespace view = mov::view;

void require(bool holds) {
  if (not holds) {
    std::abort();
  }
}

std::string as_utf8(std::string_view bytes) {
  if (core::is_valid_utf8(bytes)) {
    return std::string{bytes};
  }
  std::string text;
  for (const char c : bytes) {
    const auto byte = static_cast<std::uint8_t>(c);
    if (byte < 0x80U) {
      text += c;
    } else {
      text += static_cast<char>(0xC0U | (byte >> 6U));
      text += static_cast<char>(0x80U | (byte & 0x3FU));
    }
  }
  return text;
}

bool legal(char c) {
  constexpr std::string_view refused = "\"*/:<>?\\|";
  const auto byte = static_cast<std::uint8_t>(c);
  return byte >= 0x20U and byte != 0x7FU and not refused.contains(c);
}

/// Whether a character of `text` cannot be seen, or changes how the others
/// are: written out here, not taken from the function under test.
bool has_unseen(std::string_view text) {
  while (not text.empty()) {
    const auto c = core::utf8_decode(text);
    if (not c) {
      std::abort();
    }
    const char32_t p = c->code_point;
    if ((p >= 0x80 and p < 0xA1) or p == 0xAD or p == 0x61C or p == 0x180E or
        (p >= 0x200B and p <= 0x200F) or (p >= 0x2028 and p <= 0x202E) or
        (p >= 0x2060 and p <= 0x206F) or p == 0x3164 or p == 0xFEFF or
        (p >= 0xFFF9 and p <= 0xFFFF) or (p >= 0xE0000 and p <= 0xE007F)) {
      return true;
    }
    text.remove_prefix(c->length);
  }
  return false;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  // libFuzzer hands bytes; a station's texts are characters.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  const std::string_view bytes{reinterpret_cast<const char*>(data), size};
  const std::size_t nul = std::min(bytes.find('\0'), bytes.size());
  const auto id = core::StationKey::make(as_utf8(bytes.substr(0, nul)));
  std::string rest = as_utf8(bytes.substr(std::min(nul + 1, bytes.size())));
  std::erase(rest, '\0');
  const auto name = core::StationText::make(std::move(rest));
  const auto place = core::Location::make({.lat = 0.0, .lon = 0.0});
  if (not id or not name or not place) {
    return 0;
  }
  const std::string stem = view::file_stem(
      {view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0},
       {.id = *id,
        .name = *name,
        .location = *place,
        .native = std::nullopt,
        .source = std::nullopt}});
  require(stem.starts_with("project-"));
  require(stem.size() <= 160 and core::is_valid_utf8(stem));
  require(std::ranges::all_of(stem, legal));
  require(not has_unseen(stem));
  require(not stem.ends_with(' ') and not stem.ends_with('.'));
  if (not stem.ends_with("-n1")) {  // nothing changed
    require(stem.contains(id->view()) and stem.contains(name->view()));
  }
  // A layer's name comes from its file too: the id is the file's here.
  const std::string made = view::layer_file_name(
      "marks", {.name = name->view(), .file = id->view()}, "csv");
  require(made.starts_with("marks") and made.ends_with(".csv"));
  require(made.size() <= 80 and core::is_valid_utf8(made));
  require(std::ranges::all_of(made, legal) and not has_unseen(made));
  return 0;
}
