// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// libFuzzer target: the XML pull scanner. Laws:
//  - no crash, UB or hang;
//  - the events nest: each End is of the innermost Start, never deeper than
//    max_depth, one root, no text outside it, none that says nothing and
//    never two in a row;
//  - the offsets point at what they name, and go forward;
//  - names follow the grammar, an element's attributes differ;
//  - what it accepts it accepts again written from its events, with the same
//    events, so each reference is replaced exactly once;
//  - an element skipped leaves the events after its End;
//  - a refusal is a ParseError at a line of the text.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/io/detail/xml_scan.hpp"
#include "mov/io/error.hpp"
#include "xml_test_support.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

namespace xml = mov::io::detail::xml;
using mov::test::xml_events;
using mov::test::xml_written;

void require(bool law) {
  if (not law) {
    std::abort();
  }
}

bool name_ok(std::string_view name) {
  return not name.empty() and
         (mov::core::ascii::is_alpha(name.front()) or name.front() == '_') and
         std::ranges::all_of(name,
                             [](char c) {
                               return mov::core::ascii::is_alnum(c) or
                                      c == '_' or c == '.' or c == '-';
                             }) and
         not mov::core::ascii::equal_ignore_case(name.substr(0, 3), "xml");
}

/// Follows the events of a text and holds them to the laws.
class Nesting {
 public:
  explicit Nesting(std::string_view text) : text_{text} {}

  void operator()(const xml::Start& tag) {
    require(name_ok(tag.name) and (not open_.empty() or not rooted_));
    require(tag.offset >= at_ and tag.offset < tag.end);
    require(tag.end <= text_.size());
    require(text_[tag.offset] == '<' and text_[tag.end - 1] == '>');
    require(text_.substr(tag.offset + 1).starts_with(tag.name));
    require(tag.line == 1 + static_cast<std::size_t>(std::ranges::count(
                                text_.substr(0, tag.offset), '\n')));
    std::set<std::string_view> names;
    require(tag.attributes.size() <= xml::max_attributes and
            std::ranges::all_of(tag.attributes, [&](const xml::Attribute& a) {
              return name_ok(a.name) and names.insert(a.name).second;
            }));
    rooted_ = true;
    after_text_ = false;
    at_ = tag.end;
    open_.push_back(tag.name);
    require(open_.size() <= xml::max_depth);
  }
  void operator()(const xml::End& end) {
    require(not open_.empty() and open_.back() == end.name);
    open_.pop_back();
    after_text_ = false;
  }
  void operator()(const xml::Text& text) {
    require(not open_.empty() and not after_text_ and not text.value.empty());
    require(text.offset >= at_ and text.offset < text_.size());
    at_ = text.offset;
    after_text_ = true;
  }
  void operator()(xml::Finished /*finished*/) { std::abort(); }

  void finish() const { require(rooted_ and open_.empty()); }

 private:
  std::string_view text_;
  std::vector<std::string_view> open_;
  std::size_t at_ = 0;
  bool rooted_ = false;
  bool after_text_ = false;
};

/// Equal but for where they stand in their texts.
bool same(const xml::Event& a, const xml::Event& b) {
  return std::visit(
      mov::core::Overloaded{
          [](const xml::Start& x, const xml::Start& y) {
            return x.name == y.name and x.attributes == y.attributes;
          },
          [](const xml::End& x, const xml::End& y) { return x == y; },
          [](const xml::Text& x, const xml::Text& y) {
            return x.value == y.value;
          },
          [](const auto& /*x*/, const auto& /*y*/) { return false; }},
      a, b);
}

/// Skips the element of the `index`th event, a Start, and compares what
/// follows with the events after its End.
void check_skip(std::string_view text, const std::vector<xml::Event>& events,
                std::size_t index) {
  auto scanner = xml::Scanner::open(text, {});
  require(scanner.has_value());
  for (std::size_t i = 0; i <= index; ++i) {
    require(scanner->next() == events[i]);
  }
  require(scanner->skip().has_value());
  // The depth after each event, from the Start's 1: its End brings it to 0.
  std::size_t depth = 0;
  const auto end = std::ranges::find_if(
      events.begin() + static_cast<std::ptrdiff_t>(index), events.end(),
      [&depth](const xml::Event& event) {
        depth += std::holds_alternative<xml::Start>(event) ? 1U : 0U;
        depth -= std::holds_alternative<xml::End>(event) ? 1U : 0U;
        return depth == 0;
      });
  require(end != events.end());
  require(std::ranges::all_of(end + 1, events.end(),
                              [&scanner](const xml::Event& event) {
                                return scanner->next() == event;
                              }));
  const auto last = scanner->next();
  require(last.has_value() and std::holds_alternative<xml::Finished>(*last));
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string text(data, data + size);
  const auto events = xml_events(text);
  if (not events) {
    const auto* error = std::get_if<mov::io::ParseError>(&events.error());
    const auto lines =
        static_cast<std::size_t>(std::ranges::count(text, '\n')) + 1;
    require(error != nullptr and error->line() >= 1 and error->line() <= lines);
    return 0;
  }
  Nesting nesting{text};
  for (const xml::Event& event : *events) {
    std::visit(nesting, event);
  }
  nesting.finish();
  const std::string again = xml_written(*events);
  const auto second = xml_events(again);
  require(second.has_value() and std::ranges::equal(*events, *second, same));
  // One of its elements, another for another length.
  const auto start = std::ranges::find_if(
      events->begin() + static_cast<std::ptrdiff_t>(size % events->size()),
      events->end(), [](const xml::Event& event) {
        return std::holds_alternative<xml::Start>(event);
      });
  if (start != events->end()) {
    check_skip(text, *events,
               static_cast<std::size_t>(start - events->begin()));
  }
  return 0;
}
