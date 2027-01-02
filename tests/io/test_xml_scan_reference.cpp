// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// The XML pull scanner against a real XML reader, QXmlStreamReader: a text
// the scanner accepts, Qt accepts too, with the same elements, attributes and
// text. The texts are the fuzz seeds and mutants of small documents. (The
// reverse does not hold: the scanner refuses much that is XML, by design.)

#include <QByteArray>
#include <QString>
#include <QXmlStreamAttributes>
#include <QXmlStreamReader>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/io/detail/xml_scan.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"
#include "xml_test_support.hpp"

namespace {

namespace xml = mov::io::detail::xml;

using mov::test::xml_escaped;
using mov::test::xml_events;
using mov::test::xml_written;

constexpr std::string_view blanks{" \t\r\n"};

/// The document as Qt reads it, written as xml_written does; nullopt when it
/// is not XML to Qt, or has what the scanner must refuse.
std::optional<std::string> by_qt(std::string_view text) {
  QXmlStreamReader reader{
      QByteArray{text.data(), static_cast<qsizetype>(text.size())}};
  std::string out;
  // The characters since the last tag, and whether they say anything.
  std::string between;
  const auto flush = [&] {
    if (between.find_first_not_of(blanks) != std::string::npos) {
      out += xml_escaped(between);
    }
    between.clear();
  };
  while (not reader.atEnd()) {
    switch (reader.readNext()) {
      case QXmlStreamReader::StartElement:
        flush();
        out += "<" + reader.qualifiedName().toString().toStdString();
        for (const auto& a : reader.attributes()) {
          out += " " + a.qualifiedName().toString().toStdString() + "=\"" +
                 xml_escaped(a.value().toString().toStdString()) + "\"";
        }
        out += ">";
        break;
      case QXmlStreamReader::EndElement:
        flush();
        out += "</" + reader.qualifiedName().toString().toStdString() + ">";
        break;
      case QXmlStreamReader::Characters:
        if (reader.isCDATA()) {
          return std::nullopt;
        }
        between += reader.text().toString().toStdString();
        break;
      case QXmlStreamReader::DTD:
      case QXmlStreamReader::EntityReference:
      case QXmlStreamReader::ProcessingInstruction:
        return std::nullopt;
      default:
        break;
    }
  }
  return reader.hasError() ? std::nullopt : std::optional{out};
}

bool is_blank(const xml::Event& event) {
  const auto* text = std::get_if<xml::Text>(&event);
  return text != nullptr and
         text->value.find_first_not_of(blanks) == std::string::npos;
}

/// Whether the scanner accepts the text, which Qt must then read alike. Qt
/// does not say which white space was written as a reference, so a text of
/// nothing else is left out here.
bool agrees_with_qt(std::string_view text) {
  auto ours = xml_events(text);
  if (not ours) {
    return false;
  }
  std::erase_if(*ours, is_blank);
  INFO("text: " << std::string{text});
  const auto theirs = by_qt(text);
  REQUIRE(theirs.has_value());
  CHECK(xml_written(*ours) == theirs.value_or(""));
  return true;
}

constexpr std::array<std::string_view, 44> pieces{
    "<",
    ">",
    "/",
    "/>",
    "!",
    "?",
    "-",
    "--",
    "&",
    "#",
    ";",
    "\"",
    "'",
    "=",
    " ",
    "\t",
    "\n",
    "\r\n",
    "\r",
    "a",
    "]]>",
    "]]",
    "<!--",
    "-->",
    "<!-- -->",
    "&amp;",
    "&lt;",
    "&#65;",
    "&#x10FFFF;",
    "&#xA;",
    "\xC3\xA9",
    "\xFF",
    "xmlns",
    "<?xml version=\"1.0\"?>",
    "<![CDATA[x]]>",
    "<b/>",
    "<b>",
    "</b>",
    "</a>",
    "<!DOCTYPE a [<!ENTITY e \"x\">]>",
    "&e;",
    "&#0;",
    "a:b=\"1\"",
    "<?p x?>"};

class Mutator {
 public:
  explicit Mutator(std::uint64_t seed) : random_{seed} {}

  std::string operator()(std::string text) {
    const std::size_t edits = 1 + below(3);
    for (std::size_t e = 0; e < edits; ++e) {
      const std::size_t at = below(text.size() + 1);
      if (below(3) == 0) {
        text.erase(at, below(4));
      } else {
        text.insert(at, pieces.at(below(pieces.size())));
      }
    }
    return text;
  }

 private:
  // Not uniform_int_distribution: its numbers differ between the standard
  // libraries, and a failure must repeat.
  std::size_t below(std::size_t n) { return random_() % n; }

  std::mt19937_64 random_;
};

}  // namespace

TEST_CASE("the XML fuzz seeds agree with QXmlStreamReader",
          "[io][wire][xml][qt]") {
  std::size_t accepted = 0;
  for (const auto& entry :
       std::filesystem::directory_iterator{mov::test::fixture("io/xml_scan")}) {
    accepted += agrees_with_qt(mov::test::read_bytes(entry.path())) ? 1U : 0U;
  }
  CHECK(accepted > 0);
}

TEST_CASE("XML mutants agree with QXmlStreamReader", "[io][wire][xml][qt]") {
  constexpr std::array<std::string_view, 4> bases{
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<a x=\"1\">\n"
      "  <b y='&#x42;&quot;'>text &amp; more</b>\n"
      "  <!-- a comment --><b/>\n"
      "</a>\n",
      "<a><b><a>1</a><a>2</a></b> tail </a>", "\xEF\xBB\xBF<a>x</a>",
      "<a\r\n b = '1'><!---->1\r\n2\r3</a ><!-- end -->\n"};
  Mutator mutant{20270101};
  constexpr std::size_t per_base = 5000;
  std::size_t accepted = 0;
  for (const std::string_view base : bases) {
    CHECK(agrees_with_qt(base));
    for (std::size_t i = 0; i < per_base; ++i) {
      accepted += agrees_with_qt(mutant(std::string{base})) ? 1U : 0U;
    }
  }
  // Both verdicts were exercised.
  CHECK(accepted > per_base / 10);
  CHECK(accepted < bases.size() * per_base);
}
