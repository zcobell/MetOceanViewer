// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// The XML pull scanner: the events of a document, what it refuses and where,
// and its bounds. What it accepts is compared with Qt's reader in
// test_xml_scan_reference.cpp (label qt). NDBC's list, its first user, has
// its own cases in test_ndbc_stations.cpp.

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <expected>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/joined.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/detail/xml_scan.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "wire_test_support.hpp"
#include "xml_test_support.hpp"

namespace {

namespace xml = mov::io::detail::xml;
using mov::io::ParseErrc;
using mov::io::ReadContext;
using mov::test::parse_error_in;
using mov::test::xml_events;
using mov::test::xml_written;

std::vector<xml::Event> events(std::string_view text) {
  INFO(text);
  auto r = xml_events(text);
  REQUIRE(r.has_value());
  return *std::move(r);
}

/// The texts between the tags.
std::vector<xml::Text> texts(std::string_view text) {
  std::vector<xml::Text> out;
  for (const xml::Event& event : events(text)) {
    if (const auto* t = std::get_if<xml::Text>(&event)) {
      out.push_back(*t);
    }
  }
  return out;
}

std::string repeated(std::string_view text, std::size_t count) {
  return mov::core::joined(std::views::repeat(text, count), "");
}

std::string nested(std::size_t depth) {
  return repeated("<a>", depth) + repeated("</a>", depth);
}

}  // namespace

TEST_CASE("the events of nested elements with attributes and text",
          "[io][wire][xml]") {
  // As a tide service and a river service answer.
  constexpr std::string_view text =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      "<tide>\n"
      "  <location name='Bergen' code=\"BGO\">\n"
      "    <level value=\"78.6\"/>\n"
      "    <unit>cm &amp; m</unit>\n"
      "  </location>\n"
      "</tide>\n";
  CHECK(events(text) ==
        std::vector<xml::Event>{
            xml::Start{.name = "tide",
                       .attributes = {},
                       .offset = 39,
                       .line = 2,
                       .end = 45,
                       .self_closing = false},
            xml::Start{.name = "location",
                       .attributes = {{.name = "name", .value = "Bergen"},
                                      {.name = "code", .value = "BGO"}},
                       .offset = 48,
                       .line = 3,
                       .end = 83,
                       .self_closing = false},
            xml::Start{.name = "level",
                       .attributes = {{.name = "value", .value = "78.6"}},
                       .offset = 88,
                       .line = 4,
                       .end = 109,
                       .self_closing = true},
            xml::End{.name = "level"},
            xml::Start{.name = "unit",
                       .attributes = {},
                       .offset = 114,
                       .line = 5,
                       .end = 120,
                       .self_closing = false},
            xml::Text{.value = "cm & m", .offset = 120},
            xml::End{.name = "unit"}, xml::End{.name = "location"},
            xml::End{.name = "tide"}});
}

TEST_CASE("after the end comes the end again", "[io][wire][xml]") {
  auto scanner = xml::Scanner::open("<a/>", {});
  REQUIRE(scanner.has_value());
  CHECK(std::holds_alternative<xml::Start>(scanner->next().value()));
  CHECK(std::holds_alternative<xml::End>(scanner->next().value()));
  CHECK(std::holds_alternative<xml::Finished>(scanner->next().value()));
  CHECK(std::holds_alternative<xml::Finished>(scanner->next().value()));
}

TEST_CASE("after an error comes the same error", "[io][wire][xml]") {
  auto scanner = xml::Scanner::open("<a><b></a>", {});
  REQUIRE(scanner.has_value());
  CHECK(scanner->next().has_value());
  CHECK(scanner->next().has_value());
  const auto first = scanner->next();
  CHECK(parse_error_in(first).column() == 8);
  CHECK(scanner->next() == first);
}

TEST_CASE("text: references, line ends, comments", "[io][wire][xml]") {
  CHECK(texts("<a>1.5</a>") ==
        std::vector<xml::Text>{{.value = "1.5", .offset = 3}});
  CHECK(texts("<a>&lt;&gt;&amp;&quot;&apos;&#65;&#x42;&#xe9;</a>") ==
        std::vector<xml::Text>{{.value = "<>&\"'AB\xC3\xA9", .offset = 3}});
  CHECK(texts("<a>x\r\ny\rz\n</a>") ==
        std::vector<xml::Text>{{.value = "x\ny\nz\n", .offset = 3}});
  // A comment does not cut a value in two.
  CHECK(texts("<a>1<!-- of -->2</a>") ==
        std::vector<xml::Text>{{.value = "12", .offset = 3}});
  // The text begins with its blanks, its offset says where it says something.
  CHECK(texts("<a> \n <!-- x --> y </a>") ==
        std::vector<xml::Text>{{.value = " \n  y ", .offset = 17}});
  CHECK(texts("<a>1<b/>2</a>") ==
        std::vector<xml::Text>{{.value = "1", .offset = 3},
                               {.value = "2", .offset = 8}});
  // Two closing brackets are only text.
  CHECK(texts("<a>x]]</a>") ==
        std::vector<xml::Text>{{.value = "x]]", .offset = 3}});
}

TEST_CASE("white space alone is no text, unless written as a reference",
          "[io][wire][xml]") {
  CHECK(texts("<a> \t\r\n<b> </b><!-- c --> </a>").empty());
  CHECK(texts("<a> &#32;</a>") ==
        std::vector<xml::Text>{{.value = "  ", .offset = 4}});
}

TEST_CASE("everything outside the grammar is refused where it is",
          "[io][wire][xml]") {
  struct Case {
    std::string_view text;
    std::size_t offset;  // as line 1's column
  };
  for (const Case c : {
           // No DTD, so no entity but the five.
           Case{.text = "<!DOCTYPE a><a/>", .offset = 0},
           Case{.text = "<!DOCTYPE a [<!ENTITY e \"x\">]><a>&e;</a>",
                .offset = 0},
           Case{.text = "<!DOCTYPE a SYSTEM \"file:///etc/passwd\"><a/>",
                .offset = 0},
           Case{.text = "<a><!DOCTYPE a></a>", .offset = 3},
           Case{.text = "<a><!ENTITY e \"x\"></a>", .offset = 3},
           Case{.text = "<a>&e;</a>", .offset = 3},
           Case{.text = "<a>x&nbsp;</a>", .offset = 4},
           Case{.text = "<a>&LT;</a>", .offset = 3},
           Case{.text = "<a>&lt</a>", .offset = 3},
           Case{.text = "<a>&</a>", .offset = 3},
           Case{.text = "<a>&#0;</a>", .offset = 3},
           Case{.text = "<a>&#xD800;</a>", .offset = 3},
           Case{.text = "<a>&#x110000;</a>", .offset = 3},
           Case{.text = "<a>&#X41;</a>", .offset = 3},
           Case{.text = "<a>&#1114112;</a>", .offset = 3},
           // As U+0041 would be in 32 bits.
           Case{.text = "<a>&#4294967361;</a>", .offset = 3},
           Case{.text = "<a>&#x;</a>", .offset = 3},
           Case{.text = "<a>&#0000000000;</a>", .offset = 3},
           // No CDATA section, no processing instruction, no namespace.
           Case{.text = "<a><![CDATA[x]]></a>", .offset = 3},
           Case{.text = "<a>x]]>y</a>", .offset = 4},
           Case{.text = "<a><?php ?></a>", .offset = 3},
           Case{.text = "<a><b:c/></a>", .offset = 5},
           Case{.text = "<a xmlns=\"x\"/>", .offset = 3},
           Case{.text = "<a><XmL/></a>", .offset = 3},
           // Elements that do not nest, or do not end.
           Case{.text = "<a><b></a></b>", .offset = 8},
           Case{.text = "<a></A>", .offset = 5},
           Case{.text = "<a></aa>", .offset = 5},
           Case{.text = "<a></a", .offset = 6},
           Case{.text = "<a></ a>", .offset = 5},
           Case{.text = "<a></a b=\"1\">", .offset = 7},
           Case{.text = "<a>text", .offset = 7},
           Case{.text = "<a><b/>", .offset = 7},
           Case{.text = "<a", .offset = 2},
           Case{.text = "<a>1 < 2</a>", .offset = 5},
           Case{.text = "<a/><b/>", .offset = 4},
           Case{.text = "<a/>x", .offset = 4},
           Case{.text = "x<a/>", .offset = 0},
           Case{.text = "</a>", .offset = 0},
           Case{.text = "<!-- only -->", .offset = 13},
           Case{.text = "<a>x<!-- a -- b --></a>", .offset = 11},
       }) {
    INFO(c.text);
    const auto r = xml_events(c.text);
    CHECK(parse_error_in(r).code() == ParseErrc::corrupt_record);
    CHECK(parse_error_in(r).line() == 1);
    CHECK(parse_error_in(r).column() == c.offset);
  }
}

TEST_CASE("a reference's value counts, not its digits", "[io][wire][xml]") {
  CHECK(texts("<a>&#00000000065;&#x0000000000042;&#x10FFFF;&#1114111;</a>") ==
        std::vector<xml::Text>{
            {.value = "AB\xF4\x8F\xBF\xBF\xF4\x8F\xBF\xBF", .offset = 3}});
}

TEST_CASE("a text cut anywhere says that it ends there", "[io][wire][xml]") {
  constexpr std::string_view whole =
      "<?xml version=\"1.0\" encoding='UTF-8'?>\n"
      "<!-- by hand --><tide><at name='Troms\xC3\xB8' names=\"b&#38;c\"/>\n"
      "<unit>cm &amp; m</unit ><!-- - --></tide>";
  REQUIRE(xml_events(whole).has_value());
  for (const std::size_t length :
       std::views::iota(std::size_t{1}, whole.size())) {
    const std::string_view cut = whole.substr(0, length);
    INFO(cut);
    const auto r = xml_events(cut);
    CHECK(parse_error_in(r).code() == ParseErrc::corrupt_record);
    CHECK(parse_error_in(r).context().starts_with("the text ends "));
  }
  // What is wrong before the end is shown as it is.
  for (const std::string_view wrong : {"<a>&x;", "<a></b", "<a b c", "<a><1"}) {
    INFO(wrong);
    CHECK(not parse_error_in(xml_events(wrong))
                  .context()
                  .starts_with("the text ends "));
  }
  CHECK(parse_error_in(xml_events("<a>")).context() == "the text ends here");
  CHECK(parse_error_in(xml_events("<a>1 &am")).context() ==
        "the text ends after \"&am\"");
}

TEST_CASE("an error says its line", "[io][wire][xml]") {
  const auto r = xml_events("<a>\n <b>\n  &x;</b></a>");
  CHECK(parse_error_in(r).line() == 3);
  CHECK(parse_error_in(r).column() == 2);
}

TEST_CASE("blank texts and bytes that are no characters", "[io][wire][xml]") {
  CHECK(parse_error_in(xml_events("")).code() == ParseErrc::empty_input);
  CHECK(parse_error_in(xml_events(" \n")).code() == ParseErrc::empty_input);
  CHECK(parse_error_in(xml_events("<a>\xFF</a>")).column() == 3);
  CHECK(parse_error_in(xml_events("<a>\x01</a>")).column() == 3);
}

TEST_CASE("elements nest sixteen deep, not seventeen", "[io][wire][xml]") {
  CHECK(events(nested(xml::max_depth)).size() == 2 * xml::max_depth);
  const auto r = xml_events(nested(xml::max_depth + 1));
  CHECK(parse_error_in(r).code() == ParseErrc::too_large);
  CHECK(parse_error_in(r).column() == 3 * xml::max_depth);
  // Depth, not count: what was closed does not add to it.
  CHECK(events("<a>" + repeated("<b/>", 100) + "</a>").size() == 202);
}

TEST_CASE("sixty-four attributes on one element, not sixty-five",
          "[io][wire][xml]") {
  const auto with_attributes = [](std::size_t count) {
    return "<a" +
           mov::core::joined(std::views::iota(std::size_t{0}, count), "",
                             [](std::string& out, std::size_t i) {
                               out += " n" + std::to_string(i) + "='1'";
                             }) +
           "/>";
  };
  CHECK(xml_events(with_attributes(xml::max_attributes)).has_value());
  CHECK(parse_error_in(xml_events(with_attributes(xml::max_attributes + 1)))
            .code() == ParseErrc::too_large);
}

TEST_CASE("the two code points that are no characters", "[io][wire][xml]") {
  for (const std::string_view last : {"\xEF\xBF\xBD", "&#xFFFD;"}) {
    CHECK(xml_events("<a>" + std::string{last} + "</a>").has_value());
  }
  for (const std::string_view none :
       {"\xEF\xBF\xBE", "\xEF\xBF\xBF", "&#xFFFE;", "&#xFFFF;"}) {
    CHECK(
        parse_error_in(xml_events("<a>" + std::string{none} + "</a>")).code() ==
        ParseErrc::corrupt_record);
  }
}

TEST_CASE("a text over the limit is refused unread", "[io][wire][xml]") {
  ReadContext small;
  small.limits.max_text_bytes = 3;
  CHECK(parse_error_in(xml_events("<a/>", small)).code() ==
        ParseErrc::too_large);
  small.limits.max_text_bytes = 4;
  CHECK(xml_events("<a/>", small).has_value());
  // The context's limit may be wider than any body is.
  const std::string long_text(static_cast<std::size_t>(xml::max_bytes) + 1,
                              ' ');
  CHECK(parse_error_in(xml_events(long_text)).code() == ParseErrc::too_large);
}

TEST_CASE("a stop request ends a long scan", "[io][wire][xml]") {
  const std::string text = "<a>" + repeated("<b/>", 10'000) + "</a>";
  int polls = 0;
  ReadContext ctx;
  ctx.stop = mov::core::StopToken{[&polls] { return ++polls > 3; }};
  const auto r = xml_events(text, ctx);
  REQUIRE(not r.has_value());
  CHECK(std::holds_alternative<mov::io::Cancelled>(r.error()));
  CHECK(polls == 4);
}

namespace {

/// Reads up to the start of `name`, skips that element, and gives what comes
/// next.
std::expected<xml::Event, mov::io::Error> after_skipping(
    xml::Scanner& scanner, std::string_view name) {
  while (true) {
    auto event = scanner.next();
    REQUIRE(event.has_value());
    REQUIRE(not std::holds_alternative<xml::Finished>(*event));
    const auto* start = std::get_if<xml::Start>(&*event);
    if (start != nullptr and start->name == name) {
      break;
    }
  }
  return scanner.skip().and_then([&] { return scanner.next(); });
}

}  // namespace

TEST_CASE("an element is skipped through its end", "[io][wire][xml]") {
  constexpr std::string_view text =
      "<r><a x='1'>1<a><b/>2</a>3</a><c/>4<d></d></r>";
  const auto skipped = [&](std::string_view name) {
    auto scanner = xml::Scanner::open(text, {});
    REQUIRE(scanner.has_value());
    const auto next = after_skipping(*scanner, name);
    REQUIRE(next.has_value());
    return *next;
  };
  // An element of its own name inside it does not end it.
  CHECK(std::get<xml::Start>(skipped("a")).name == "c");
  CHECK(std::get<xml::Text>(skipped("b")).value == "2");
  CHECK(std::get<xml::Text>(skipped("c")).value == "4");
  CHECK(std::get<xml::End>(skipped("d")) == xml::End{.name = "r"});
  CHECK(std::holds_alternative<xml::Finished>(skipped("r")));
}

TEST_CASE("only an element that is open is skipped", "[io][wire][xml]") {
  auto scanner = xml::Scanner::open("<r>1<a>2</a>3</r>", {});
  REQUIRE(scanner.has_value());
  // None has started.
  CHECK(scanner->skip().has_value());
  CHECK(std::get<xml::Start>(scanner->next().value()).name == "r");
  CHECK(std::get<xml::Text>(scanner->next().value()).value == "1");
  CHECK(std::get<xml::Start>(scanner->next().value()).name == "a");
  // From inside it, too.
  CHECK(std::get<xml::Text>(scanner->next().value()).value == "2");
  CHECK(scanner->skip().has_value());
  CHECK(scanner->skip().has_value());  // over by now
  CHECK(std::get<xml::Text>(scanner->next().value()).value == "3");
  CHECK(std::holds_alternative<xml::End>(scanner->next().value()));
  CHECK(std::holds_alternative<xml::Finished>(scanner->next().value()));
}

TEST_CASE("what is skipped is checked all the same", "[io][wire][xml]") {
  auto scanner = xml::Scanner::open("<r><a>&x;</a></r>", {});
  REQUIRE(scanner.has_value());
  const auto r = after_skipping(*scanner, "a");
  CHECK(parse_error_in(r).column() == 6);
  CHECK(scanner->next() == r);
}

// The names of the events are views of the text, so it is not a temporary.
template <class Text>
concept scannable = requires(Text&& text, const ReadContext& ctx) {
  xml::Scanner::open(std::forward<Text>(text), ctx);
};
static_assert(scannable<const std::string&> and scannable<std::string&> and
              scannable<std::string_view> and scannable<decltype(("<a/>"))>);
static_assert(not scannable<std::string> and not scannable<const std::string>);

TEST_CASE("events written as a text give the same events", "[io][wire][xml]") {
  const auto first =
      events("<r a='&#10;\"&gt;'>\n <b>1 &amp; 2</b><!-- x --><c/> t\r\n</r>");
  const std::string text = xml_written(first);
  CHECK(text == "<r a=\"&#10;&#34;&#62;\"><b>1 &#38; 2</b><c></c> t&#10;</r>");
  CHECK(xml_written(events(text)) == text);
}

TEST_CASE("attributes of a namespace are accepted where they are asked for",
          "[io][xml]") {
  const auto starts = [](std::string_view text) {
    auto scanner = xml::Scanner::open(text, ReadContext{},
                                      xml::QualifiedAttributes::accepted);
    REQUIRE(scanner.has_value());
    return scanner->next();
  };
  SECTION("with their names as they are written") {
    const auto event = starts(R"(<a xmlns="u" xmlns:x="v" x:b="1" b="2"/>)");
    REQUIRE(event.has_value());
    const auto* const tag = std::get_if<xml::Start>(&*event);
    REQUIRE(tag != nullptr);
    CHECK(tag->attributes ==
          std::vector<xml::Attribute>{{.name = "xmlns", .value = "u"},
                                      {.name = "xmlns:x", .value = "v"},
                                      {.name = "x:b", .value = "1"},
                                      {.name = "b", .value = "2"}});
  }
  SECTION("and nothing else is") {
    for (const std::string_view text :
         {R"(<a x:b:c="1"/>)", R"(<a x:="1"/>)", R"(<a :b="1"/>)",
          R"(<a xmla="1"/>)", R"(<a xml:lang="en"/>)", R"(<x:a/>)",
          R"(<a x:b="1" x:b="2"/>)"}) {
      INFO(text);
      CHECK(parse_error_in(starts(text)).code() == ParseErrc::corrupt_record);
    }
  }
}
