// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "../session_text.hpp"
#include "decode.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/coops.hpp"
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
  unknown.unknown_word = true;
  return unknown;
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
        if (latest == nullptr) {
          return between_in(v).transform([](const core::TimeRange& range) {
            return core::QueryRange{core::Between{.range = range}};
          });
        }
        if (json::member(v, "from") != nullptr or
            json::member(v, "to") != nullptr) {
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
        const auto known = core::parse_quantity_token(token);
        if (known and not standard_name) {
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

Decoded<core::SeriesMeta> Reader::meta_in(const Value& v,
                                          std::string_view path) {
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
      .and_then([&](auto&& parts) -> Decoded<core::SeriesMeta> {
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
          return std::unexpected{fault(ParseErrc::bad_member, v)};
        }
        return *std::move(with_datum);
      });
}

Decoded<catalog::CatalogKind> Reader::network_of(const Value& v,
                                                 std::string_view path) {
  return token_of(v, path, [](std::string_view word) {
    return core::parse_data_source(word).and_then(catalog::kind_of);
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
        return io::collect(
                   [&] {
                     return code_of<core::usgs::ParameterCode>(v, "parameter");
                   },
                   [&] { return sublocation_of(v); },
                   [&] { return datum_by_in(v, path); })
            .transform([&](auto&& parts) {
              auto& [parameter, sublocation, by] = parts;
              return NetworkChoice{UsgsStation{
                  .id = std::move(id),
                  .pick = UsgsPick{
                      .series = {.parameter = parameter,
                                 .sublocation = std::move(sublocation)},
                      .datum_by = by}}};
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

Decoded<NetworkChoice> Reader::choice_in(const Value& v,
                                         std::string_view path) {
  return none_of(v, {"layer", "station", "mark"})
      .and_then([&] { return required(v, "network"); })
      .and_then([&](const Value* network) {
        return network_of(*network, std::string{path} + ".network");
      })
      .and_then([&](catalog::CatalogKind kind) {
        return std::visit(
            [&](auto provider) { return choice_in(provider, v, path); }, kind);
      });
}

Decoded<std::optional<LayerStation>> Reader::place_in(const Value& v) const {
  return io::collect(
             [&] {
               return at(v, "layer", [this](const Value& n) {
                 return index_of(n, layers_.size());
               });
             },
             [&] { return required(v, "station"); })
      .and_then([&](const auto& parts) -> Decoded<std::optional<LayerStation>> {
        const auto& [l, station] = parts;
        const LayerPlace& layer = layers_[l];
        if (std::holds_alternative<MarkLine>(layer.lines)) {
          return std::unexpected{fault(ParseErrc::out_of_range, *station)};
        }
        const auto* const lines = std::get_if<SeriesLines>(&layer.lines);
        return index_of(*station,
                        lines != nullptr ? lines->stations : limits::stations)
            .transform([&layer](std::size_t s) {
              return layer.kept.transform([s](std::size_t kept) {
                return LayerStation{.layer = kept, .station = s};
              });
            });
      });
}

Decoded<std::optional<StationPick>> Reader::pick_of(const Value& v,
                                                    std::string_view path) {
  return opened(v, pick_keep, path)
      .and_then([&]() -> Decoded<std::optional<StationPick>> {
        if (json::member(v, "layer") != nullptr) {
          return none_of(v, {"network", "id", "product", "interval", "datum",
                             "datum_by", "parameter", "sublocation", "column",
                             "mark"})
              .and_then([&] { return place_in(v); })
              .transform([](const std::optional<LayerStation>& place) {
                return place.transform(
                    [](const LayerStation& p) { return StationPick{p}; });
              });
        }
        return left_out_if_newer(choice_in(v, path))
            .transform([](std::optional<NetworkChoice> choice) {
              return std::move(choice).transform([](NetworkChoice&& c) {
                return std::visit(
                    [](auto&& s) { return StationPick{std::move(s)}; },
                    std::move(c));
              });
            });
      });
}

std::string Reader::subject_of_pick(const Value& v) {
  for (const std::string_view name : {"id", "network"}) {
    const Value* const text = json::member(v, name);
    if (text != nullptr and json::as_string(*text) != nullptr) {
      return subject_of(*json::as_string(*text));
    }
  }
  return {};
}

}  // namespace mov::io::detail::session
