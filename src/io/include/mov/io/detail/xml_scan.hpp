// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// A pull scanner of the XML that gauge networks answer with. Private to
// mov::io (public only because the tests and the fuzz targets include it).

#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/stop_token.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io::detail::xml {

/// An attribute as XML reports it: its name, and its value with the
/// entity and character references replaced.
struct Attribute {
  std::string name;
  std::string value;
  friend bool operator==(const Attribute&, const Attribute&) = default;
};

/// An element's start tag. `name` is a view of the scanned text.
struct Start {
  std::string_view name;
  /// In document order.
  std::vector<Attribute> attributes;
  /// Where its `<` is: the offset in the text, and the 1-based line.
  std::size_t offset;
  std::size_t line;
  /// The offset past its `>`.
  std::size_t end;
  /// Written `<name/>`. Its End follows all the same.
  bool self_closing;
  friend bool operator==(const Start&, const Start&) = default;
};

/// An element's end, its start tag's `/>` included. `name` is a view of the
/// scanned text.
struct End {
  std::string_view name;
  friend bool operator==(const End&, const End&) = default;
};

/// The characters between two tags, references replaced, comments taken out
/// and line ends made `\n`. White space alone is not reported (the
/// indentation between elements), so an element of blanks looks empty; white
/// space beside other characters is kept, and so is any that is written as a
/// reference.
struct Text {
  std::string value;
  /// The offset of the first character or reference that is not literal
  /// white space.
  std::size_t offset;
  friend bool operator==(const Text&, const Text&) = default;
};

/// The root element is closed and only white space and comments followed.
struct Finished {
  friend constexpr bool operator==(Finished, Finished) = default;
};

using Event = std::variant<Start, End, Text, Finished>;

/// At most this many attributes on one element.
inline constexpr std::size_t max_attributes = 64;

/// The deepest element: the root is at depth 1.
inline constexpr std::size_t max_depth = 16;

/// The longest text scanned, which is the longest body a fetch accepts.
inline constexpr std::uintmax_t max_bytes = std::uintmax_t{64} << 20;

/// Whether an attribute may have a name in a namespace (`xsi:type`) or
/// declare one (`xmlns`, `xmlns:xsi`). Its name is then given as it is written.
/// An element's name has none in either case.
enum class QualifiedAttributes : std::uint8_t { refused, accepted };

/// Scans a text as the part of XML 1.0 below, one event at a time, and
/// refuses everything else, so a service that changes its format is noticed:
///
///   document  ::= BOM? XMLDecl? Misc* element Misc*
///   XMLDecl   ::= '<?xml' (S name Eq '"'value'"')+ S? '?>'
///                 version="1.0", then optionally encoding="UTF-8" (any
///                 case), then optionally standalone="yes"|"no"; either
///                 quote
///   Misc      ::= S | Comment
///   Comment   ::= '<!--' text without '--' '-->'
///   element   ::= '<' name Attrs ('/>' | '>' content '</' name S? '>')
///   content   ::= (element | Comment | character | reference)*
///                 a character is not '<' or '&', nor the '>' of ']]>'
///   Attrs     ::= (S name S? '=' S? quoted)* S?
///   name      ::= [A-Za-z_][A-Za-z0-9_.-]*, not starting with "xml" in
///                 any case (no namespaces, no reserved names); an
///                 attribute's is unique in its element
///   quoted    ::= '"' ... '"' | "'" ... "'": no '<', no byte below
///                 0x20 (XML would turn a literal tab, CR or LF into a
///                 space), '&' only as a reference
///   reference ::= &lt; &gt; &amp; &quot; &apos;
///                 &#digits; or &#xhex; of an XML character
///
/// So no DTD and with it no entity but the five, which closes the ways to
/// make a small text large; no CDATA section and no processing instruction,
/// since no network read here sends one.
///
/// The whole text must be UTF-8 of XML characters (no control byte but tab,
/// CR and LF, no U+FFFE or U+FFFF). Errors: ParseError `corrupt_record` at
/// the first byte outside the grammar (context: the text from there, or, when
/// it goes no further, as a body cut short does, that it ends),
/// `empty_input` for a blank text, `too_large` for a text over max_bytes or
/// the context's max_text_bytes, an element over max_attributes or below
/// max_depth; Cancelled (polled every 4096 events).
class Scanner {
 public:
  /// `text` must outlive the scanner and the names of its events.
  [[nodiscard]] static std::expected<Scanner, Error> open(
      std::string_view text, const ReadContext& ctx,
      QualifiedAttributes qualified = QualifiedAttributes::refused);
  /// Not of a temporary string, which would leave the names dangling.
  template <std::same_as<std::string> Temporary>
  static std::expected<Scanner, Error> open(
      Temporary&& text, const ReadContext& ctx,
      QualifiedAttributes qualified = QualifiedAttributes::refused) = delete;
  template <std::same_as<std::string> Temporary>
  static std::expected<Scanner, Error> open(
      const Temporary&& text, const ReadContext& ctx,
      QualifiedAttributes qualified = QualifiedAttributes::refused) = delete;

  /// The next event. After Finished it is Finished again, and after an error
  /// the same error.
  [[nodiscard]] std::expected<Event, Error> next();

  /// Goes past the element of the last Start, whatever it holds: the next
  /// event is the one after its End. What is skipped is checked as if it were
  /// read. Nothing when its End has been given, or no element has started.
  [[nodiscard]] std::expected<void, Error> skip();

 private:
  using Step = std::expected<void, Error>;
  enum class Place : std::uint8_t { before_root, inside, after_root };

  Scanner(std::string_view text, core::StopToken stop,
          QualifiedAttributes qualified)
      : text_{text}, stop_{std::move(stop)}, qualified_{qualified} {}

  [[nodiscard]] std::expected<Event, Error> advance();
  /// The error of `code` at pos_.
  [[nodiscard]] std::unexpected<Error> fail(
      ParseErrc code = ParseErrc::corrupt_record) const;
  /// What began at `start` is not of the grammar, seen at pos_: the error is
  /// where it began.
  [[nodiscard]] std::unexpected<Error> fail_from(std::size_t start);
  [[nodiscard]] std::unexpected<Error> cut_short() const;
  [[nodiscard]] bool ends_here() const noexcept;
  [[nodiscard]] bool at_end() const noexcept { return pos_ >= text_.size(); }
  [[nodiscard]] std::string_view rest() const noexcept;
  bool consume(std::string_view literal) noexcept;
  bool skip_space() noexcept;
  template <class Pred>
  [[nodiscard]] std::size_t end_of_run(Pred pred) const;
  [[nodiscard]] std::size_t line();

  [[nodiscard]] std::expected<std::string_view, Error> name();
  [[nodiscard]] std::expected<std::string_view, Error> free_name();
  [[nodiscard]] std::expected<std::string_view, Error> attribute_name();
  [[nodiscard]] std::expected<char, Error> opening_quote();
  [[nodiscard]] std::expected<Attribute, Error> pseudo_attribute();
  [[nodiscard]] Step declaration();
  [[nodiscard]] Step comment();
  [[nodiscard]] Step misc();
  [[nodiscard]] Step reference(std::string& out);
  [[nodiscard]] Step character_reference(std::string& out, std::uint32_t base);
  [[nodiscard]] Step quoted(std::string& out);
  [[nodiscard]] Step attribute(std::vector<Attribute>& into);
  [[nodiscard]] std::expected<std::optional<Text>, Error> text();
  [[nodiscard]] std::expected<Event, Error> start_tag();
  [[nodiscard]] std::expected<Event, Error> end_tag();
  [[nodiscard]] Event close();

  std::string_view text_;
  core::StopToken stop_;
  QualifiedAttributes qualified_;
  std::size_t pos_ = 0;
  Place place_ = Place::before_root;
  /// The open elements' names, the root's first.
  std::vector<std::string_view> open_;
  /// The depth of the last Start's element.
  std::optional<std::size_t> last_start_;
  /// The last event was a self-closing start tag: its End is due.
  bool end_due_ = false;
  std::size_t events_ = 0;
  /// The line of counted_: lines are counted forward only.
  std::size_t line_ = 1;
  std::size_t counted_ = 0;
  std::optional<Error> failed_;
};

}  // namespace mov::io::detail::xml
