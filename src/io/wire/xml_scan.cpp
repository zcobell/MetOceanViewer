// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// The XML pull scanner: a hand-written recognizer of the constructs the
// networks' answers use.

#include "mov/io/detail/xml_scan.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/utf8.hpp"
#include "mov/io/detail/text_position.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io::detail::xml {

namespace {

constexpr std::string_view utf8_bom{"\xEF\xBB\xBF"};
constexpr std::string_view xml_space{" \t\r\n"};
constexpr std::size_t stop_poll_events = 4096;

// The largest XML character.
constexpr std::uint32_t max_code_point = 0x10FFFF;
constexpr std::uint32_t hex_base = 16;
constexpr std::uint32_t decimal_base = 10;

// The marks of more than one character. A text that stops inside one has been
// cut there.
constexpr std::array<std::string_view, 6> marks{"<!--", "-->", "<?xml",
                                                "?>",   "/>",  "</"};

struct Entity {
  std::string_view name;
  char replacement;
};
constexpr std::array<Entity, 5> predefined{
    {{.name = "lt", .replacement = '<'},
     {.name = "gt", .replacement = '>'},
     {.name = "amp", .replacement = '&'},
     {.name = "quot", .replacement = '"'},
     {.name = "apos", .replacement = '\''}}};

// XML 1.0 Char: #x9 | #xA | #xD | [#x20-#xD7FF] | [#xE000-#xFFFD] |
// [#x10000-#x10FFFF].
[[nodiscard]] constexpr bool is_xml_char(std::uint32_t c) noexcept {
  constexpr std::uint32_t surrogates_begin = 0xD800;
  constexpr std::uint32_t private_use_begin = 0xE000;
  constexpr std::uint32_t non_characters_begin = 0xFFFE;
  constexpr std::uint32_t supplementary_begin = 0x10000;
  constexpr std::uint32_t tab = 0x9;
  constexpr std::uint32_t lf = 0xA;
  constexpr std::uint32_t cr = 0xD;
  constexpr std::uint32_t space = 0x20;
  return c == tab or c == lf or c == cr or
         (c >= space and c < surrogates_begin) or
         (c >= private_use_begin and c < non_characters_begin) or
         (c >= supplementary_begin and c <= max_code_point);
}

[[nodiscard]] constexpr bool is_name_start(char c) noexcept {
  return core::ascii::is_alpha(c) or c == '_';
}

[[nodiscard]] constexpr bool is_name_char(char c) noexcept {
  return core::ascii::is_alnum(c) or c == '_' or c == '.' or c == '-';
}

// `c` as UTF-8 (c is an XML character, so at most U+10FFFF).
void append_utf8(std::string& out, std::uint32_t c) {
  constexpr std::uint32_t one_byte = 0x80;
  constexpr std::uint32_t two_bytes = 0x800;
  constexpr std::uint32_t three_bytes = 0x10000;
  constexpr std::uint32_t six_bits = 0x3F;
  constexpr std::uint32_t continuation = 0x80;
  const auto byte = [&out](std::uint32_t b) {
    out.push_back(static_cast<char>(static_cast<unsigned char>(b)));
  };
  if (c < one_byte) {
    byte(c);
  } else if (c < two_bytes) {
    byte(0xC0U | (c >> 6U));
    byte(continuation | (c & six_bits));
  } else if (c < three_bytes) {
    byte(0xE0U | (c >> 12U));
    byte(continuation | ((c >> 6U) & six_bits));
    byte(continuation | (c & six_bits));
  } else {
    byte(0xF0U | (c >> 18U));
    byte(continuation | ((c >> 12U) & six_bits));
    byte(continuation | ((c >> 6U) & six_bits));
    byte(continuation | (c & six_bits));
  }
}

[[nodiscard]] std::optional<std::uint32_t> digit_value(char c) noexcept {
  if (core::ascii::is_digit(c)) {
    return static_cast<std::uint32_t>(c - '0');
  }
  const char lower = core::ascii::to_lower(c);
  if (lower >= 'a' and lower <= 'f') {
    return static_cast<std::uint32_t>(lower - 'a') + decimal_base;
  }
  return std::nullopt;
}

// The offset of the first byte that is not UTF-8 of an XML character, or
// nullopt when every byte is.
[[nodiscard]] std::optional<std::size_t> first_bad_character(
    std::string_view text) noexcept {
  constexpr std::string_view non_characters_prefix{"\xEF\xBF"};
  constexpr unsigned char fffe_last = 0xBE;
  for (std::size_t at = 0; at < text.size();) {
    const std::string_view rest = text.substr(at);
    const std::size_t n = core::utf8_sequence_length(rest);
    if (n == 0) {
      return at;
    }
    const auto lead = static_cast<unsigned char>(rest[0]);
    if (n == 1 and not is_xml_char(lead)) {
      return at;
    }
    if (n == 3 and rest.starts_with(non_characters_prefix) and
        static_cast<unsigned char>(rest[2]) >= fffe_last) {
      return at;  // U+FFFE, U+FFFF
    }
    at += n;
  }
  return std::nullopt;
}

// Whether `rest` is the first bytes of a UTF-8 character whose others are not
// there.
[[nodiscard]] bool is_cut_character(std::string_view rest) {
  constexpr std::size_t longest = 4;
  // The lowest and the highest continuation byte: every lead byte takes one of
  // them next.
  constexpr std::array<std::string_view, 2> others{"\x80\x80\x80",
                                                   "\xBF\xBF\xBF"};
  return not rest.empty() and rest.size() < longest and
         std::ranges::any_of(
             others,
             [rest](std::string_view other) {
               const std::string whole = std::string{rest} + std::string{other};
               return core::utf8_sequence_length(whole) > rest.size();
             });
}

[[nodiscard]] bool declaration_ok(const std::vector<Attribute>& a) {
  std::size_t i = 0;
  if (a.empty() or a[0].name != "version" or a[0].value != "1.0") {
    return false;
  }
  ++i;
  if (i < a.size() and a[i].name == "encoding") {
    if (not core::ascii::equal_ignore_case(a[i].value, "utf-8")) {
      return false;
    }
    ++i;
  }
  if (i < a.size() and a[i].name == "standalone") {
    if (a[i].value != "yes" and a[i].value != "no") {
      return false;
    }
    ++i;
  }
  return i == a.size();
}

}  // namespace

std::expected<Scanner, Error> Scanner::open(std::string_view text,
                                            const ReadContext& ctx,
                                            QualifiedAttributes qualified) {
  const std::uintmax_t limit = std::min(ctx.limits.max_text_bytes, max_bytes);
  if (text.size() > limit) {
    return std::unexpected{
        Error{ParseError::make(ParseErrc::too_large, {.line = 1},
                               std::to_string(text.size()) + " bytes, limit " +
                                   std::to_string(limit))}};
  }
  if (ctx.stop.stop_requested()) {
    return std::unexpected{Error{Cancelled{}}};
  }
  Scanner s{text, ctx.stop, qualified};
  if (text.starts_with(utf8_bom)) {
    s.pos_ = utf8_bom.size();
  }
  if (text.find_first_not_of(xml_space, s.pos_) == std::string_view::npos) {
    return s.fail(ParseErrc::empty_input);
  }
  if (const auto bad = first_bad_character(text)) {
    s.pos_ = *bad;
    return is_cut_character(s.rest()) ? s.cut_short() : s.fail();
  }
  if (s.rest().starts_with("<?xml")) {
    if (auto d = s.declaration(); not d) {
      return std::unexpected{std::move(d).error()};
    }
  }
  return s;
}

std::expected<Event, Error> Scanner::next() {
  if (failed_) {
    return std::unexpected{*failed_};
  }
  auto event = advance();
  if (not event) {
    failed_ = event.error();
  }
  return event;
}

std::expected<Event, Error> Scanner::advance() {
  if (events_++ % stop_poll_events == 0 and stop_.stop_requested()) {
    return std::unexpected{Error{Cancelled{}}};
  }
  if (std::exchange(end_due_, false)) {
    return close();
  }
  if (place_ == Place::inside) {
    auto between = text();
    if (not between) {
      return std::unexpected{std::move(between).error()};
    }
    if (*between) {
      return Event{**std::move(between)};
    }
    return rest().starts_with("</") ? end_tag() : start_tag();
  }
  if (auto m = misc(); not m) {
    return std::unexpected{std::move(m).error()};
  }
  if (place_ == Place::before_root) {
    return start_tag();
  }
  if (not at_end()) {
    return fail();
  }
  return Event{Finished{}};
}

std::expected<void, Error> Scanner::skip() {
  // A start tag inside it is the last one then.
  const auto depth = last_start_;
  while (depth and open_.size() >= *depth) {
    if (auto event = next(); not event) {
      return std::unexpected{std::move(event).error()};
    }
  }
  return {};
}

std::unexpected<Error> Scanner::fail(ParseErrc code) const {
  if (code == ParseErrc::corrupt_record and ends_here()) {
    return cut_short();
  }
  return std::unexpected{Error{error_at_offset(code, text_, pos_)}};
}

std::unexpected<Error> Scanner::fail_from(std::size_t start) {
  const bool cut = ends_here();
  pos_ = start;
  return cut ? cut_short() : fail();
}

// The error of a text that ends before what began at pos_ does.
std::unexpected<Error> Scanner::cut_short() const {
  return std::unexpected{Error{ParseError::make(
      ParseErrc::corrupt_record, where_of(text_, pos_),
      at_end() ? std::string{"the text ends here"}
               : "the text ends after \"" + std::string{rest()} + "\"")}};
}

// Whether nothing is left, or only the beginning of a mark.
bool Scanner::ends_here() const noexcept {
  return std::ranges::any_of(marks, [this](std::string_view mark) {
    return mark.starts_with(rest());
  });
}

std::string_view Scanner::rest() const noexcept {
  return text_.substr(std::min(pos_, text_.size()));
}

bool Scanner::consume(std::string_view literal) noexcept {
  if (not rest().starts_with(literal)) {
    return false;
  }
  pos_ += literal.size();
  return true;
}

// Skips white space; whether there was any.
bool Scanner::skip_space() noexcept {
  const std::size_t before = pos_;
  pos_ = std::min(text_.find_first_not_of(xml_space, pos_), text_.size());
  return pos_ != before;
}

// Where the run of `pred` characters from pos_ ends.
template <class Pred>
std::size_t Scanner::end_of_run(Pred pred) const {
  const std::string_view r = rest();
  return pos_ + static_cast<std::size_t>(std::ranges::find_if_not(r, pred) -
                                         r.begin());
}

// The 1-based line of pos_, counted forward from the last one asked for.
std::size_t Scanner::line() {
  line_ += static_cast<std::size_t>(
      std::ranges::count(text_.substr(counted_, pos_ - counted_), '\n'));
  counted_ = pos_;
  return line_;
}

std::expected<std::string_view, Error> Scanner::name() {
  const std::size_t start = pos_;
  if (at_end() or not is_name_start(text_[pos_])) {
    return fail();
  }
  pos_ = end_of_run(is_name_char);
  return text_.substr(start, pos_ - start);
}

// A name that XML does not keep for itself, refused where it starts.
std::expected<std::string_view, Error> Scanner::free_name() {
  auto n = name();
  constexpr std::string_view reserved = "xml";
  if (n and
      core::ascii::equal_ignore_case(n->substr(0, reserved.size()), reserved)) {
    pos_ -= n->size();
    return fail();
  }
  return n;
}

// The name of an attribute: where they are accepted, also `prefix:name` and
// the declaration of a namespace.
std::expected<std::string_view, Error> Scanner::attribute_name() {
  if (qualified_ == QualifiedAttributes::refused) {
    return free_name();
  }
  const std::size_t start = pos_;
  const auto first = name();
  if (not first) {
    return first;
  }
  const bool is_prefix = consume(":");
  if (is_prefix) {
    if (const auto local = name(); not local) {
      return local;
    }
  }
  constexpr std::string_view reserved = "xml";
  if (*first != "xmlns" and core::ascii::equal_ignore_case(
                                first->substr(0, reserved.size()), reserved)) {
    pos_ = start;
    return fail();
  }
  return text_.substr(start, pos_ - start);
}

std::expected<char, Error> Scanner::opening_quote() {
  const char quote = at_end() ? '\0' : text_[pos_];
  if (quote != '"' and quote != '\'') {
    return fail();
  }
  ++pos_;
  return quote;
}

// A pseudo-attribute of the XML declaration: S name Eq quoted, its value
// plain ASCII letters, digits, '.', '-' and '_'.
std::expected<Attribute, Error> Scanner::pseudo_attribute() {
  const auto n = name();
  if (not n) {
    return std::unexpected{n.error()};
  }
  skip_space();
  if (not consume("=")) {
    return fail();
  }
  skip_space();
  const auto quote = opening_quote();
  if (not quote) {
    return std::unexpected{quote.error()};
  }
  const std::size_t end = end_of_run(is_name_char);
  Attribute a{.name = std::string{*n},
              .value = std::string{text_.substr(pos_, end - pos_)}};
  pos_ = end;
  if (not consume(std::string_view{&*quote, 1})) {
    return fail();
  }
  return a;
}

Scanner::Step Scanner::declaration() {
  const std::size_t start = pos_;
  pos_ += std::string_view{"<?xml"}.size();
  std::vector<Attribute> attributes;
  while (true) {
    const bool spaced = skip_space();
    if (consume("?>")) {
      break;
    }
    if (not spaced) {
      return fail();
    }
    auto a = pseudo_attribute();
    if (not a) {
      return std::unexpected{std::move(a).error()};
    }
    attributes.push_back(*std::move(a));
  }
  if (not declaration_ok(attributes)) {
    pos_ = start;
    return fail();
  }
  return {};
}

// A comment after its "<!--".
Scanner::Step Scanner::comment() {
  const std::size_t end = text_.find("--", pos_);
  if (end == std::string_view::npos) {
    pos_ = text_.size();
    return fail();
  }
  pos_ = end;
  return consume("-->") ? Step{} : fail();
}

// White space and comments.
Scanner::Step Scanner::misc() {
  while (true) {
    skip_space();
    if (not consume("<!--")) {
      return {};
    }
    if (auto c = comment(); not c) {
      return c;
    }
  }
}

// A reference from its '&', appended to `out`; a bad one is reported there.
Scanner::Step Scanner::reference(std::string& out) {
  const std::size_t start = pos_;
  const auto replaced = [&]() -> Step {
    ++pos_;
    if (consume("#x")) {
      return character_reference(out, hex_base);
    }
    if (consume("#")) {
      return character_reference(out, decimal_base);
    }
    const auto entity =
        std::ranges::find_if(predefined, [this](const Entity& e) {
          return rest().starts_with(e.name) and
                 rest().substr(e.name.size()).starts_with(';');
        });
    if (entity == predefined.end()) {
      pos_ = end_of_run(is_name_char);
      return fail();
    }
    pos_ += entity->name.size() + 1;
    out.push_back(entity->replacement);
    return {};
  };
  auto r = replaced();
  if (not r) {
    return fail_from(start);
  }
  return r;
}

Scanner::Step Scanner::character_reference(std::string& out,
                                           std::uint32_t base) {
  std::uint32_t c = 0;
  const std::size_t first = pos_;
  while (not at_end() and text_[pos_] != ';') {
    const auto d = digit_value(text_[pos_]);
    if (not d or *d >= base) {
      return fail();
    }
    c = c * base + *d;
    // As long as it passes this, the next step cannot overflow.
    if (c > max_code_point) {
      return fail();
    }
    ++pos_;
  }
  if (pos_ == first or not consume(";") or not is_xml_char(c)) {
    return fail();
  }
  append_utf8(out, c);
  return {};
}

Scanner::Step Scanner::quoted(std::string& out) {
  const auto quote = opening_quote();
  if (not quote) {
    return std::unexpected{quote.error()};
  }
  while (true) {
    const std::size_t end = end_of_run([q = *quote](char c) {
      return c != q and c != '&' and c != '<' and
             static_cast<unsigned char>(c) >= ' ';
    });
    out += text_.substr(pos_, end - pos_);
    pos_ = end;
    if (consume(std::string_view{&*quote, 1})) {
      return {};
    }
    if (at_end() or text_[pos_] != '&') {
      return fail();
    }
    if (auto r = reference(out); not r) {
      return r;
    }
  }
}

Scanner::Step Scanner::attribute(std::vector<Attribute>& into) {
  const std::size_t at = pos_;
  const auto n = attribute_name();
  if (not n) {
    return std::unexpected{n.error()};
  }
  // At the end of the text the name can go on, in the whole one.
  if (not at_end() and std::ranges::contains(into, *n, &Attribute::name)) {
    pos_ = at;
    return fail();
  }
  if (into.size() == max_attributes) {
    pos_ = at;
    return fail(ParseErrc::too_large);
  }
  skip_space();
  if (not consume("=")) {
    return fail();
  }
  skip_space();
  Attribute a{.name = std::string{*n}, .value = {}};
  if (auto v = quoted(a.value); not v) {
    return v;
  }
  into.push_back(std::move(a));
  return {};
}

// The characters up to the next tag (or whatever else a '<' starts), nullopt
// when they are all literal white space.
std::expected<std::optional<Text>, Error> Scanner::text() {
  Text out{.value = {}, .offset = 0};
  bool blank = true;
  const auto seen = [&] {
    out.offset = blank ? pos_ : out.offset;
    blank = false;
  };
  while (not at_end()) {
    const char c = text_[pos_];
    if (c == '&') {
      seen();
      if (auto r = reference(out.value); not r) {
        return std::unexpected{std::move(r).error()};
      }
    } else if (c == '<') {
      if (not consume("<!--")) {
        break;
      }
      if (auto comment_end = comment(); not comment_end) {
        return std::unexpected{std::move(comment_end).error()};
      }
    } else if (c == '\r') {
      // XML reads CR LF, and a CR alone, as one LF.
      pos_ += rest().starts_with("\r\n") ? std::size_t{2} : std::size_t{1};
      out.value.push_back('\n');
    } else if (rest().starts_with("]]>")) {
      return fail();
    } else {
      if (not xml_space.contains(c)) {
        seen();
      }
      out.value.push_back(c);
      ++pos_;
    }
  }
  return blank ? std::nullopt : std::optional{std::move(out)};
}

std::expected<Event, Error> Scanner::start_tag() {
  const std::size_t at = pos_;
  const std::size_t line = this->line();
  const auto n = consume("<") ? free_name()
                              : std::expected<std::string_view, Error>{fail()};
  if (not n) {
    return fail_from(at);  // what follows the '<' is no element of ours
  }
  if (open_.size() == max_depth) {
    pos_ = at;
    return fail(ParseErrc::too_large);
  }
  Start tag{.name = *n,
            .attributes = {},
            .offset = at,
            .line = line,
            .end = at,
            .self_closing = false};
  while (true) {
    const bool spaced = skip_space();
    tag.self_closing = consume("/>");
    if (tag.self_closing or consume(">")) {
      break;
    }
    if (not spaced) {
      return fail();
    }
    if (auto a = attribute(tag.attributes); not a) {
      return std::unexpected{std::move(a).error()};
    }
  }
  tag.end = pos_;
  end_due_ = tag.self_closing;
  open_.push_back(*n);
  last_start_ = open_.size();
  place_ = Place::inside;
  return Event{std::move(tag)};
}

// The end tag of the innermost open element, from its "</".
std::expected<Event, Error> Scanner::end_tag() {
  consume("</");
  const std::size_t at = pos_;
  const auto n = name();
  if (not n or *n != open_.back()) {
    if (not n or open_.back().starts_with(*n)) {
      return fail_from(at);
    }
    pos_ = at;
    return fail();
  }
  skip_space();
  if (not consume(">")) {
    return fail();
  }
  return close();
}

// The innermost open element is over.
Event Scanner::close() {
  const End end{.name = open_.back()};
  open_.pop_back();
  if (open_.empty()) {
    place_ = Place::after_root;
  }
  return end;
}

}  // namespace mov::io::detail::xml
