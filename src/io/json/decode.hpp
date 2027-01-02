// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// From JSON values to ours, for the formats that MetOceanViewer writes itself:
// the station catalog (docs/station-catalog.md) and the session
// (docs/session-format.md). Private to src/io/json/.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/json.hpp"
#include "mov/io/error.hpp"
#include "mov/io/warning.hpp"

namespace mov::io::detail::json {

/// A failure and where it is in the body, so that the first one in document
/// order can be the one reported.
struct Fault {
  std::size_t offset;
  Error error;
  /// Whether it is damage, or leaves out no more than the part it is in.
  enum class Means : std::uint8_t {
    damage,
    /// A word that this reader does not know: in a file of a newer minor
    /// version, no damage.
    unknown_word,
    /// A network that the format has and this program was built without: in
    /// no file damage.
    network_not_built
  };
  Means means = Means::damage;
};

template <class T>
using Decoded = std::expected<T, Fault>;

/// Members and tokens the reader does not know, by where they are. In a file
/// of this minor or an older one the first is an error; in a newer one each
/// path is a warning with its count.
class Unknowns {
 public:
  static constexpr std::size_t max_paths = 32;

  void add(std::string path, std::size_t offset, std::size_t count = 1);
  /// Adds another body's; their places are not kept.
  void add_counts(const Unknowns& other);

  /// Where the first one is.
  [[nodiscard]] std::optional<std::size_t> first() const noexcept {
    return first_;
  }

  /// Appends a `newer_content_ignored` for each path.
  void report(std::vector<Warning>& warnings) const;

 private:
  std::map<std::string, std::size_t, std::less<>> counts_;
  std::size_t other_ = 0;
  std::optional<std::size_t> first_;
};

/// Decodes the values of one body: each function takes a value of the kind it
/// is named for, and says where another one is.
class Decoder {
 public:
  /// `body`, which must outlive the decoder, is what the values were parsed
  /// from.
  explicit Decoder(std::string_view body) : body_{body} {}

  [[nodiscard]] Unknowns& unknowns() noexcept { return unknowns_; }

  [[nodiscard]] Fault fault(ParseErrc code, std::size_t offset) const {
    return Fault{.offset = offset, .error = error_at(code, body_, offset)};
  }
  [[nodiscard]] Fault fault(ParseErrc code, const Value& at) const {
    return fault(code, at.offset);
  }

  /// Records the members of `object` that `keep` does not name.
  void note_unknown(const Value& object, const Keep& keep,
                    std::string_view path);

  [[nodiscard]] Decoded<const Value*> required(const Value& object,
                                               std::string_view name) const;
  [[nodiscard]] Decoded<const Object*> object_of(const Value& v) const;
  [[nodiscard]] Decoded<const Array*> array_of(const Value& v) const;
  [[nodiscard]] Decoded<std::string_view> string_of(const Value& v) const;
  [[nodiscard]] Decoded<double> number_of(const Value& v) const;
  [[nodiscard]] Decoded<bool> bool_of(const Value& v) const;
  [[nodiscard]] Decoded<core::StationText> text_of(const Value& v) const;
  /// An optional text member: absent is empty text.
  [[nodiscard]] Decoded<core::StationText> optional_text(
      const Value& object, std::string_view name) const;
  [[nodiscard]] Decoded<std::chrono::sys_days> date_of(const Value& v) const;
  [[nodiscard]] Decoded<core::Time> timestamp_of(const Value& v) const;
  /// `first` and `last` of an object, either absent.
  [[nodiscard]] Decoded<core::ValidRange> validity_of(
      const Value& object) const;
  /// `sublocation`: absent is the main sensor; present, a Sublocation.
  [[nodiscard]] Decoded<std::optional<core::usgs::Sublocation>> sublocation_of(
      const Value& row) const;
  /// `unit`: absent is none; present, text parse_unit reads.
  [[nodiscard]] Decoded<std::optional<core::Unit>> unit_of(
      const Value& row) const;

  /// A series of a USGS site, kept with usgs_series_keep. `path` is where its
  /// unknown members are said to be.
  [[nodiscard]] Decoded<core::usgs::SeriesInfo> usgs_series_of(
      const Value& row, std::string_view path);

  /// The member `name` of `object`: a USGS code (`Code::make`, exactly as
  /// written).
  template <class Code>
  [[nodiscard]] Decoded<Code> code_of(const Value& object,
                                      std::string_view name) const {
    return required(object, name).and_then([this](const Value* v) {
      return string_of(*v).and_then([&](std::string_view s) -> Decoded<Code> {
        const auto code = Code::make(s);
        if (not code) {
          return std::unexpected{fault(ParseErrc::bad_member, *v)};
        }
        return *code;
      });
    });
  }

 private:
  std::string_view body_;
  Unknowns unknowns_;
};

/// What is kept of a USGS series.
extern const Keep usgs_series_keep;

struct Version {
  unsigned major;
  unsigned minor;
  friend constexpr bool operator==(Version, Version) = default;
};

/// "<major>.<minor>": digits without a leading zero (but "0"), at most 9 each.
[[nodiscard]] std::optional<Version> parse_version(std::string_view text);

/// What a file is, before anything else in it is judged: its `format`, which
/// must be `format` (else `not_this_format`), and its `version`, whose major
/// must be `major` (else `unsupported_version`; `bad_version` for no version).
[[nodiscard]] std::expected<Version, Error> identify(const Value& root,
                                                     std::string_view format,
                                                     unsigned major);

}  // namespace mov::io::detail::json
