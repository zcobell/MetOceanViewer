// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>

#include "../session_text.hpp"
#include "decode.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/type_list.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/io/detail/json.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/session_header.hpp"
#include "mov/io/detail/station_catalog_text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"
#include "session_decode.hpp"
#include "session_keep.hpp"
#include "session_reader.hpp"

namespace mov::io::detail::session {

Decoded<std::string_view> Reader::word_of(const Value& v) const {
  return string_of(v).and_then(
      [&](std::string_view s) -> Decoded<std::string_view> {
        if (s.size() > limits::string_bytes) {
          return std::unexpected{fault(ParseErrc::too_large, v)};
        }
        return s;
      });
}

Decoded<core::StationText> Reader::name_of(const Value& v) const {
  return word_of(v).and_then([&](std::string_view) { return text_of(v); });
}

Fault Reader::unknown_word(const Value& v, std::string_view path,
                           std::string_view word) {
  unknowns().add(std::string{path} + "=" + subject_of(word), v.offset);
  Fault unknown = fault(ParseErrc::bad_member, v);
  unknown.means = Fault::Means::unknown_word;
  return unknown;
}

Fault Reader::no_alternative(const Value& v, const Keep& keep) const {
  Fault none = fault(ParseErrc::bad_member, v);
  const json::Object* const members = json::as_object(v);
  const bool has_a_later_one =
      members != nullptr and
      not std::ranges::all_of(*members, [&keep](const json::Member& m) {
        return std::ranges::contains(keep.fields, std::string_view{m.name},
                                     &Field::name);
      });
  none.means =
      has_a_later_one ? Fault::Means::unknown_word : Fault::Means::damage;
  return none;
}

Decoded<std::int64_t> Reader::integer_of(const Value& v, std::int64_t low,
                                         std::int64_t high) const {
  const auto n = json::as_int(v);
  if (not n) {
    return std::unexpected{fault(ParseErrc::bad_member, v)};
  }
  if (*n < low or *n > high) {
    return std::unexpected{fault(ParseErrc::out_of_range, v)};
  }
  return *n;
}

Decoded<std::size_t> Reader::index_of(const Value& v, std::size_t end) const {
  return integer_of(v, 0, static_cast<std::int64_t>(end) - 1)
      .transform([](std::int64_t n) { return static_cast<std::size_t>(n); });
}

Decoded<std::chrono::milliseconds> Reader::ms_of(const Value& v) const {
  return integer_of(v, -core::max_abs_time_ms, core::max_abs_time_ms)
      .transform([](std::int64_t n) { return std::chrono::milliseconds{n}; });
}

Decoded<core::Time> Reader::time_of(const Value& v) const {
  return ms_of(v).transform(
      [](std::chrono::milliseconds ms) { return core::Time{ms}; });
}

Decoded<core::Length> Reader::meters_of(const Value& v) const {
  return number_of(v).transform(
      [](double m) { return core::Length::in(m, LengthUnit::meter); });
}

Decoded<core::Length> Reader::elevation_of(const Value& v) const {
  return number_of(v).and_then([&](double m) -> Decoded<core::Length> {
    const auto height = core::checked_elevation(m, LengthUnit::meter);
    if (not height) {
      return std::unexpected{fault(ParseErrc::out_of_range, v)};
    }
    return *height;
  });
}

Decoded<core::Location> Reader::location_of(const Value& lat,
                                            const Value& lon) const {
  return io::collect([&] { return number_of(lat); },
                     [&] { return number_of(lon); })
      .and_then([&](const auto& at) -> Decoded<core::Location> {
        const auto [y, x] = at;
        const auto place = core::Location::make({.lat = y, .lon = x});
        if (not place) {
          const bool of_lat =
              place.error() == core::LocationError::latitude_out_of_range;
          return std::unexpected{
              fault(ParseErrc::out_of_range, of_lat ? lat : lon)};
        }
        return *place;
      });
}

Decoded<core::Location> Reader::position_in(const Value& v) const {
  return io::collect([&] { return required(v, "lat"); },
                     [&] { return required(v, "lon"); })
      .and_then([&](const auto& at) {
        return location_of(*std::get<0>(at), *std::get<1>(at));
      });
}

Decoded<core::TimeRange> Reader::bounds_of(const Value& v,
                                           std::string_view path) {
  return opened(v, bounds_keep, path).and_then([&] { return between_in(v); });
}

Decoded<core::TimeRange> Reader::between_in(const Value& v) const {
  const auto time = [this](const Value& t) { return time_of(t); };
  return io::collect([&] { return at(v, "from", time); },
                     [&] { return at(v, "to", time); })
      .and_then([&](const auto& ends) -> Decoded<core::TimeRange> {
        const auto [from, to] = ends;
        const auto range = core::TimeRange::make(from, to);
        if (not range) {
          return std::unexpected{fault(ParseErrc::out_of_range, v)};
        }
        return *range;
      });
}

Decoded<core::QueryRange> Reader::range_of(const Value& v,
                                           std::string_view path) {
  return opened(v, range_keep, path)
      .and_then([&]() -> Decoded<core::QueryRange> {
        const Value* const latest = json::member(v, "latest_ms");
        const bool is_between = json::member(v, "from") != nullptr or
                                json::member(v, "to") != nullptr;
        if (latest == nullptr and not is_between) {
          return std::unexpected{no_alternative(v, range_keep)};
        }
        if (latest == nullptr) {
          return between_in(v).transform([](const core::TimeRange& range) {
            return core::QueryRange{core::Between{.range = range}};
          });
        }
        if (is_between) {
          return std::unexpected{fault(ParseErrc::bad_member, v)};
        }
        return ms_of(*latest).and_then(
            [&](std::chrono::milliseconds ms) -> Decoded<core::QueryRange> {
              const auto span = core::WindowSpan::make(ms);
              if (not span) {
                return std::unexpected{fault(ParseErrc::out_of_range, *latest)};
              }
              return core::QueryRange{core::Latest{.span = *span}};
            });
      });
}

Decoded<core::VerticalDatum> Reader::datum_of(const Value& v,
                                              std::string_view path) {
  return token_of(v, path, catalog::vertical_datum_of);
}

Decoded<core::Unit> Reader::unit_text_of(const Value& v) const {
  return word_of(v).and_then([&](std::string_view s) -> Decoded<core::Unit> {
    auto unit = core::parse_unit(s);
    if (not unit) {
      return std::unexpected{fault(ParseErrc::bad_member, v)};
    }
    return *std::move(unit);
  });
}

Decoded<core::QuantityId> Reader::quantity_in(const Value& v) const {
  const auto word = [this](const Value& s) { return word_of(s); };
  return io::collect([&] { return at(v, "quantity", word); },
                     [&] { return if_there(v, "standard_name", word); })
      .and_then([&](const auto& names) -> Decoded<core::QuantityId> {
        const auto& [token, standard_name] = names;
        // Also with a standard name: the token was the file's own when that
        // was written, and the registry has grown since.
        if (const auto known = core::parse_quantity_token(token)) {
          return core::QuantityId{*known};
        }
        auto generic = core::GenericQuantity::parse(
            {.token = token, .standard_name = standard_name.value_or("")});
        if (not generic) {
          return std::unexpected{fault(ParseErrc::bad_member, v)};
        }
        return core::QuantityId{*std::move(generic)};
      });
}

Decoded<core::SeriesMeta> Reader::meta_in(const Value& v, std::string_view path,
                                          std::vector<Warning>& warnings) {
  return io::collect([&] { return quantity_in(v); },
                     [&] {
                       return if_there(v, "label", [this](const Value& s) {
                         return name_of(s);
                       });
                     },
                     [&] {
                       return if_there(v, "unit", [this](const Value& s) {
                         return unit_text_of(s);
                       });
                     },
                     [&] {
                       return if_there(v, "datum", [&](const Value& s) {
                         return datum_of(s, std::string{path} + ".datum");
                       });
                     })
      .transform([&](auto&& parts) {
        auto& [quantity, label, unit, datum] = parts;
        auto meta = core::SeriesMeta::make(
            {.quantity = std::move(quantity),
             .label = label ? std::string{label->view()} : std::string{},
             .unit = std::move(unit)});
        if (not datum) {
          return meta;
        }
        auto with_datum = meta.assume_datum(*datum);
        if (not with_datum) {
          // What is known now of the quantity, and was not when the file was
          // written: it is no height.
          warnings.push_back(
              {.code = WarningCode::session_datum_dropped,
               .subject = std::string{core::token(meta.quantity())}});
          return meta;
        }
        return *std::move(with_datum);
      });
}

Decoded<Reader::Network> Reader::network_of(const Value& v,
                                            std::string_view path) {
  const auto is_named = [](std::string_view word) {
    return [word]<class P>() { return core::to_token(P::source) == word; };
  };
  return word_of(v).and_then([&](std::string_view word) -> Decoded<Network> {
    std::optional<Network> named;
    std::ignore = core::any_of_types(core::AppNetworks{}, [&]<class P>() {
      const bool is_it = is_named(word).template operator()<P>();
      if (is_it) {
        named = P{};
      }
      return is_it;
    });
    if (named) {
      return *named;
    }
    if (core::any_of_types(core::EveryNetwork{}, is_named(word))) {
      Fault absent = fault(ParseErrc::bad_member, v);
      absent.means = Fault::Means::network_not_built;
      return std::unexpected{std::move(absent)};
    }
    return std::unexpected{unknown_word(v, path, word)};
  });
}

Decoded<DatumPickedBy> Reader::datum_by_in(const Value& v,
                                           std::string_view path) {
  return at(v, "datum_by", [&](const Value& s) {
    return token_of(s, std::string{path} + ".datum_by", datum_by_tokens);
  });
}

Decoded<void> Reader::none_of(
    const Value& v, std::initializer_list<std::string_view> names) const {
  const auto found = std::ranges::find_if(names, [&v](std::string_view name) {
    return json::member(v, name) != nullptr;
  });
  if (found != names.end()) {
    return std::unexpected{
        fault(ParseErrc::bad_member, *json::member(v, *found))};
  }
  return {};
}

Decoded<CoopsPick> Reader::coops_pick_in(const Value& v,
                                         std::string_view path) {
  const auto word = [this](const Value& s) { return word_of(s); };
  return io::collect([&] { return at(v, "product", word); },
                     [&] { return if_there(v, "interval", word); },
                     [&] {
                       return at(v, "datum", [&](const Value& s) {
                         return token_of(s, std::string{path} + ".datum",
                                         catalog::coops_datum_of);
                       });
                     },
                     [&] { return datum_by_in(v, path); })
      .and_then([&](const auto& parts) -> Decoded<CoopsPick> {
        const auto& [name, interval, datum, by] = parts;
        const auto product =
            product_of({.product = name, .interval = interval});
        if (not product) {
          return std::unexpected{unknown_word(
              *json::member(v, "product"), std::string{path} + ".product",
              std::string{name} + " " + std::string{interval.value_or("")})};
        }
        return CoopsPick{.product = *product, .datum = datum, .datum_by = by};
      });
}

Decoded<NetworkChoice> Reader::choice_in(core::provider::Coops /*of*/,
                                         const Value& v,
                                         std::string_view path) {
  const bool picked = json::member(v, "product") != nullptr;
  return none_of(v, {"parameter", "sublocation", "column"})
      .and_then([&] {
        return picked ? Decoded<void>{}
                      : none_of(v, {"interval", "datum", "datum_by"});
      })
      .and_then([&] { return id_in<core::provider::Coops>(v); })
      .and_then([&](auto id) -> Decoded<NetworkChoice> {
        if (not picked) {
          return CoopsStation{.id = std::move(id)};
        }
        return coops_pick_in(v, path).transform([&](const CoopsPick& pick) {
          return NetworkChoice{CoopsStation{.id = std::move(id), .pick = pick}};
        });
      });
}

Decoded<core::usgs::ByParameter> Reader::parameter_in(const Value& v) const {
  return io::collect(
             [&] { return code_of<core::usgs::ParameterCode>(v, "parameter"); },
             [&] { return sublocation_of(v); })
      .transform([](auto&& parts) {
        auto& [parameter, sublocation] = parts;
        return core::usgs::ByParameter{.parameter = parameter,
                                       .sublocation = std::move(sublocation)};
      });
}

Decoded<NetworkChoice> Reader::choice_in(core::provider::Usgs /*of*/,
                                         const Value& v,
                                         std::string_view path) {
  const bool picked = json::member(v, "parameter") != nullptr;
  return none_of(v, {"product", "interval", "datum", "column"})
      .and_then([&] {
        return picked ? Decoded<void>{}
                      : none_of(v, {"sublocation", "datum_by"});
      })
      .and_then([&] { return id_in<core::provider::Usgs>(v); })
      .and_then([&](auto id) -> Decoded<NetworkChoice> {
        if (not picked) {
          return UsgsStation{.id = std::move(id)};
        }
        const auto who = [&](const Value& s) {
          return token_of(s, std::string{path} + ".datum_by", datum_by_tokens);
        };
        return io::collect([&] { return parameter_in(v); },
                           [&] { return if_there(v, "datum_by", who); })
            .transform([&](auto&& parts) {
              auto& [series, by] = parts;
              return NetworkChoice{UsgsStation{
                  .id = std::move(id),
                  .pick = UsgsPick{
                      .series = std::move(series),
                      .datum_by = by.value_or(DatumPickedBy::by_default)}}};
            });
      });
}

Decoded<NetworkChoice> Reader::choice_in(core::provider::Ndbc /*of*/,
                                         const Value& v,
                                         std::string_view path) {
  return none_of(v, {"product", "interval", "datum", "datum_by", "parameter",
                     "sublocation"})
      .and_then([&] {
        return io::collect([&] { return id_in<core::provider::Ndbc>(v); },
                           [&] {
                             return if_there(v, "column", [&](const Value& s) {
                               return token_of(s, std::string{path} + ".column",
                                               core::parse_quantity_token);
                             });
                           });
      })
      .transform([](auto&& parts) {
        auto& [id, column] = parts;
        return NetworkChoice{
            NdbcStation{.id = std::move(id), .column = column}};
      });
}

Decoded<StationInFile> Reader::place_in(const Value& v,
                                        const LayerPlaces& layers) const {
  return at(v, "layer",
            [&](const Value& n) { return layer_place_of<MarkLine>(n, layers); })
      .and_then([&](LayerInFile layer) {
        const auto* const lines =
            std::get_if<SeriesLines>(&layers.lines(layer));
        const std::size_t end =
            lines != nullptr ? lines->stations : limits::stations;
        return at(v, "station",
                  [&](const Value& n) { return index_of(n, end); })
            .transform([layer](std::size_t s) {
              return StationInFile{.layer = layer,
                                   .station = core::StationIndex{s}};
            });
      });
}

Decoded<std::optional<StationPick>> Reader::pick_of(const Value& v,
                                                    std::string_view path,
                                                    const LayerPlaces& layers) {
  return opened(v, pick_keep, path)
      .and_then([&]() -> Decoded<std::optional<StationPick>> {
        if (json::member(v, "layer") != nullptr) {
          return none_of(v, {"network", "id", "product", "interval", "datum",
                             "datum_by", "parameter", "sublocation", "column",
                             "mark"})
              .and_then([&] { return place_in(v, layers); })
              .transform([&layers](const StationInFile& place) {
                return layers.kept(place).transform(
                    [](const LayerStation& kept) { return StationPick{kept}; });
              });
        }
        const auto choice = [&](auto provider) {
          return choice_in(provider, v, path);
        };
        return if_readable(by_network(v, path, choice))
            .transform([](std::optional<NetworkChoice> known) {
              return std::move(known).transform([](NetworkChoice&& c) {
                return std::visit(
                    []<class S>(S&& s) {
                      return StationPick{std::forward<S>(s)};
                    },
                    std::move(c));
              });
            });
      });
}

std::string Reader::subject_in(const Value& v, std::string_view name) {
  const Value* const member = json::member(v, name);
  const std::string* const text =
      member != nullptr ? json::as_string(*member) : nullptr;
  return text != nullptr ? subject_of(*text) : std::string{};
}

std::string Reader::subject_of_pick(const Value& v) {
  const std::string id = subject_in(v, "id");
  return id.empty() ? subject_in(v, "network") : id;
}

}  // namespace mov::io::detail::session
