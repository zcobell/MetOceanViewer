// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include "gauge_block.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "../json_blocks.hpp"
#include "decode.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/enum_set.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/json.hpp"
#include "mov/io/detail/json_write.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/station_catalog_text.hpp"
#include "mov/io/error.hpp"

namespace mov::io::detail::json {

namespace {

namespace gauge = core::gauge;

/// The most heights of one zero: each month of some 80 years.
constexpr std::size_t max_heights = 1024;

constexpr auto above_fields = [] {
  const auto& all = core::Enumerators<core::VerticalDatum>::values;
  std::array<Field, std::tuple_size_v<std::remove_cvref_t<decltype(all)>>>
      fields{};
  std::ranges::transform(all, fields.begin(), [](core::VerticalDatum d) {
    return Field{.name = core::to_string(d), .keep = &leaf};
  });
  return fields;
}();
constexpr Keep above_keep{.fields = above_fields, .unknown_names = true};

constexpr std::array heights_fields{
    Field{.name = "since", .keep = &leaf},
    Field{.name = "above", .keep = &above_keep}};
constexpr Keep heights_keep{.fields = heights_fields, .unknown_names = true};
constexpr Keep heights_list_keep{.element = &heights_keep,
                                 .max_elements = max_heights};

constexpr std::array zero_fields{
    Field{.name = "datum", .keep = &leaf},
    Field{.name = "heights", .keep = &heights_list_keep}};
constexpr Keep zero_keep{.fields = zero_fields, .unknown_names = true};

constexpr std::array offered_fields{
    Field{.name = "key", .keep = &leaf},
    Field{.name = "label", .keep = &leaf},
    Field{.name = "quantity", .keep = &leaf},
    Field{.name = "unit", .keep = &leaf},
    Field{.name = "role", .keep = &leaf},
    Field{.name = "predicted_by", .keep = &leaf},
    Field{.name = "zero", .keep = &zero_keep},
    Field{.name = "first", .keep = &leaf},
    Field{.name = "last", .keep = &leaf}};
constexpr Keep offered_keep{.fields = offered_fields, .unknown_names = true};
constexpr Keep offered_list_keep{.element = &offered_keep,
                                 .max_elements = max_offered_series};

constexpr std::array block_fields{
    Field{.name = "type", .keep = &leaf},
    Field{.name = "credit", .keep = &leaf},
    Field{.name = "series", .keep = &offered_list_keep}};

/// Decodes one block.
class GaugeDecoder {
 public:
  GaugeDecoder(Decoder& d, core::DataSource network, std::string_view path)
      : d_{d}, network_{network}, path_{path} {}

  [[nodiscard]] Decoded<std::optional<GaugeBlock>> block_of(const Value& v) {
    if (auto o = d_.object_of(v); not o) {
      return std::unexpected{std::move(o).error()};
    }
    d_.note_unknown(v, gauge_block_keep, path_);
    const auto type = type_in(v);
    if (not type) {
      return std::unexpected{type.error()};
    }
    std::optional<core::StationText> credit;
    if (const Value* const text = member(v, "credit")) {
      auto read = d_.text_of(*text);
      if (not read) {
        return std::unexpected{std::move(read).error()};
      }
      credit = *std::move(read);
    }
    const auto list = d_.required(v, "series");
    if (not list) {
      return std::unexpected{list.error()};
    }
    return d_.array_of(**list)
        .and_then([this](const Array* rows) {
          return core::traverse(
              *rows, [this](const Value& row) { return offered_of(row); });
        })
        .and_then([&](std::vector<std::optional<gauge::OfferedSeries>> rows)
                      -> Decoded<std::optional<GaugeBlock>> {
          auto series = known_of(std::move(rows));
          if (not *type or (series.empty() and not left_out_.empty())) {
            return std::nullopt;
          }
          auto set = gauge::OfferedSet::make(std::move(series));
          if (not set) {
            return std::unexpected{bad(**list)};
          }
          return GaugeBlock{.type = **type,
                            .credit = std::move(credit),
                            .series = *std::move(set)};
        });
  }

 private:
  [[nodiscard]] Fault bad(const Value& at) const {
    return d_.fault(ParseErrc::bad_member, at);
  }

  /// One of another network is an error, and no word that is not known.
  [[nodiscard]] Decoded<std::optional<core::StationType>> type_in(
      const Value& block) {
    auto type = known_word_of(block, "type", core::parse_station_type_token);
    if (type and *type and core::source_of(**type) != network_) {
      return std::unexpected{bad(*member(block, "type"))};
    }
    return type;
  }

  /// The series that are not left out, none of which is predicted by one that
  /// is.
  [[nodiscard]] std::vector<gauge::OfferedSeries> known_of(
      std::vector<std::optional<gauge::OfferedSeries>> rows) const {
    auto series =
        core::filter_map(rows, [](std::optional<gauge::OfferedSeries>& row) {
          return std::move(row);
        });
    std::ranges::for_each(series, [this](gauge::OfferedSeries& s) {
      if (s.predicted_by and
          std::ranges::contains(left_out_, *s.predicted_by)) {
        s.predicted_by.reset();
      }
    });
    return series;
  }

  /// What `read` makes of the text of a required member.
  template <class Read>
  [[nodiscard]] auto word_of(const Value& object, std::string_view name,
                             Read read) const
      -> Decoded<
          typename std::invoke_result_t<Read, std::string_view>::value_type> {
    const auto v = d_.required(object, name);
    if (not v) {
      return std::unexpected{v.error()};
    }
    const auto text = d_.string_of(**v);
    if (not text) {
      return std::unexpected{text.error()};
    }
    auto value = read(*text);
    if (not value) {
      return std::unexpected{bad(**v)};
    }
    return *std::move(value);
  }

  /// The same of a word that a later version may add to: nullopt for one that
  /// is not known, which is counted.
  template <class Read>
  [[nodiscard]] auto known_word_of(const Value& object, std::string_view name,
                                   Read read)
      -> Decoded<std::invoke_result_t<Read, std::string_view>> {
    using Word = std::invoke_result_t<Read, std::string_view>;
    return d_.required(object, name).and_then([&](const Value* v) {
      return d_.string_of(*v).transform([&](std::string_view text) -> Word {
        Word value = read(text);
        if (not value) {
          note_word(name, text, *v);
        }
        return value;
      });
    });
  }
  /// Counts a word, of a series or (`type`) of the block, that is not known.
  void note_word(std::string_view name, std::string_view word,
                 const Value& at) {
    const std::string_view of = name == "type"    ? "."
                                : name == "datum" ? ".series[].zero."
                                                  : ".series[].";
    d_.unknowns().add(
        std::format("{}{}{}={}", path_, of, name, subject_of(word)), at.offset);
  }

  [[nodiscard]] static std::optional<core::QuantityId> quantity_of(
      std::string_view token) {
    if (const auto registry = core::parse_quantity_token(token)) {
      return core::QuantityId{*registry};
    }
    return core::GenericQuantity::parse({.token = token, .standard_name = {}})
        .transform([](core::GenericQuantity generic) {
          return core::QuantityId{std::move(generic)};
        });
  }

  [[nodiscard]] static std::optional<gauge::Role> role_of(
      std::string_view word) {
    constexpr std::array roles{gauge::Role::observed, gauge::Role::predicted};
    const auto role = std::ranges::find(roles, word, to_word);
    return role == roles.end() ? std::nullopt : std::optional{*role};
  }

  /// SeriesKey::make, as an optional.
  [[nodiscard]] static std::optional<gauge::SeriesKey> key_of(
      std::string_view text) {
    auto key = gauge::SeriesKey::make(std::string{text});
    return key ? std::optional{*std::move(key)} : std::nullopt;
  }

  /// Heights in a unit that the registry does not know. Any text is a unit,
  /// so nothing but the zero beside it tells.
  [[nodiscard]] bool has_unknown_height_unit(const Value& row,
                                             const core::QuantityId& quantity,
                                             const core::Unit& unit) {
    if (member(row, "zero") == nullptr or
        not core::datum_applicable(quantity) or
        not std::holds_alternative<core::OtherUnit>(unit)) {
      return false;
    }
    note_word("unit", core::udunits(unit), *member(row, "unit"));
    return true;
  }

  /// nullopt for one that is left out, which left_out_ has.
  [[nodiscard]] Decoded<std::optional<gauge::OfferedSeries>> offered_of(
      const Value& row) {
    if (auto o = d_.object_of(row); not o) {
      return std::unexpected{std::move(o).error()};
    }
    d_.note_unknown(row, offered_keep, std::string{path_} + ".series[]");
    auto key = word_of(row, "key", key_of);
    if (not key) {
      return std::unexpected{std::move(key).error()};
    }
    auto label = d_.required(row, "label").and_then([this](const Value* v) {
      return d_.text_of(*v);
    });
    if (not label) {
      return std::unexpected{std::move(label).error()};
    }
    auto quantity = word_of(row, "quantity", quantity_of);
    if (not quantity) {
      return std::unexpected{std::move(quantity).error()};
    }
    auto unit = word_of(row, "unit",
                        [](std::string_view s) { return core::parse_unit(s); });
    if (not unit) {
      return std::unexpected{std::move(unit).error()};
    }
    const auto role = known_word_of(row, "role", role_of);
    if (not role) {
      return std::unexpected{role.error()};
    }
    std::optional<gauge::SeriesKey> predicted_by;
    if (member(row, "predicted_by") != nullptr) {
      auto by = word_of(row, "predicted_by", key_of);
      if (not by) {
        return std::unexpected{std::move(by).error()};
      }
      predicted_by = *std::move(by);
    }
    bool is_known = role->has_value() and
                    not has_unknown_height_unit(row, *quantity, *unit);
    std::optional<gauge::Zero> zero;
    if (const Value* const v = member(row, "zero")) {
      auto read = zero_of(*v);
      if (not read) {
        return std::unexpected{std::move(read).error()};
      }
      zero = *std::move(read);
      is_known = is_known and zero.has_value();
    }
    const auto days = d_.validity_of(row);
    if (not days) {
      return std::unexpected{days.error()};
    }
    if (not is_known) {
      left_out_.push_back(*std::move(key));
      return std::nullopt;
    }
    return gauge::OfferedSeries{.key = *std::move(key),
                                .label = *std::move(label),
                                .quantity = *std::move(quantity),
                                .unit = *std::move(unit),
                                .role = **role,
                                .predicted_by = std::move(predicted_by),
                                .zero = std::move(zero),
                                .days = *days};
  }

  /// nullopt for one whose datum is not known.
  [[nodiscard]] Decoded<std::optional<gauge::Zero>> zero_of(const Value& v) {
    if (auto o = d_.object_of(v); not o) {
      return std::unexpected{std::move(o).error()};
    }
    d_.note_unknown(v, zero_keep, std::string{path_} + ".series[].zero");
    const auto native = known_word_of(v, "datum", catalog::vertical_datum_of);
    if (not native) {
      return std::unexpected{native.error()};
    }
    if (not *native) {
      return std::nullopt;
    }
    const auto list = d_.required(v, "heights");
    if (not list) {
      return std::unexpected{list.error()};
    }
    return d_.array_of(**list)
        .and_then([&](const Array* rows) {
          return core::traverse(*rows, [&](const Value& row) {
            return heights_of(row, **native);
          });
        })
        .and_then([&](std::vector<gauge::Heights> heights)
                      -> Decoded<std::optional<gauge::Zero>> {
          auto zero = gauge::Zero::make(**native, std::move(heights));
          if (not zero) {
            return std::unexpected{bad(**list)};
          }
          return *std::move(zero);
        });
  }

  [[nodiscard]] Decoded<gauge::Heights> heights_of(const Value& v,
                                                   core::VerticalDatum native) {
    if (auto o = d_.object_of(v); not o) {
      return std::unexpected{std::move(o).error()};
    }
    d_.note_unknown(v, heights_keep,
                    std::string{path_} + ".series[].zero.heights[]");
    std::optional<core::Time> since;
    if (const Value* const at = member(v, "since")) {
      const auto time = d_.timestamp_of(*at);
      if (not time) {
        return std::unexpected{time.error()};
      }
      since = *time;
    }
    std::vector<core::DatumHeight> rows;
    if (const Value* const above = member(v, "above")) {
      const auto members = d_.object_of(*above);
      if (not members) {
        return std::unexpected{members.error()};
      }
      d_.note_unknown(*above, above_keep,
                      std::string{path_} + ".series[].zero.heights[].above");
      for (const Member& m : **members) {
        const auto datum = catalog::vertical_datum_of(m.name);
        if (not datum) {
          continue;  // unknown: noted above
        }
        const auto metres = d_.number_of(m.value);
        if (not metres) {
          return std::unexpected{metres.error()};
        }
        rows.push_back(
            {.datum = *datum,
             .height = core::Length::in(
                 json_text::rounded(*metres, catalog::height_decimals),
                 core::LengthUnit::meter)});
      }
    }
    // A height of the native datum over itself is 0, or a contradiction.
    auto table = core::DatumTable::from_heights(native, rows);
    if (not table) {
      return std::unexpected{d_.fault(ParseErrc::out_of_range, v)};
    }
    return gauge::Heights{.since = since, .table = *table};
  }

  Decoder& d_;
  core::DataSource network_;
  std::string_view path_;
  /// The keys of the series that are left out.
  std::vector<gauge::SeriesKey> left_out_;
};

}  // namespace

constinit const Keep gauge_block_keep{.fields = block_fields,
                                      .unknown_names = true};

Decoded<std::optional<GaugeBlock>> gauge_block_of(Decoder& d,
                                                  const Value& block,
                                                  core::DataSource network,
                                                  std::string_view path) {
  return GaugeDecoder{d, network, path}.block_of(block);
}

}  // namespace mov::io::detail::json
