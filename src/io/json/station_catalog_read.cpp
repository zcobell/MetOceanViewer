// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Reading a station catalog (docs/station-catalog.md). The stations are
// streamed through the SAX reader (mov/io/detail/json.hpp) and decoded one
// at a time; the members that say what the file is (format, version,
// provider) may come after them, so a station's failure is kept and
// reported only after those are checked (the order of section 8.3).

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "../json_blocks.hpp"
#include "decode.hpp"
#include "gauge_block.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/enum_set.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/type_list.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/json.hpp"
#include "mov/io/detail/json_write.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/station_catalog_text.hpp"
#include "mov/io/detail/text_position.hpp"
#include "mov/io/error.hpp"
#include "mov/io/gzip.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/text_file.hpp"
#include "mov/io/warning.hpp"

namespace mov::io {

namespace {

namespace json = detail::json;
namespace tokens = detail::catalog;
using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;
using json::Decoded;
using json::Fault;
using json::Field;
using json::Keep;
using json::Value;

// ---- what is kept
// ------------------------------------------------------------

constexpr std::size_t max_sources = 256;
constexpr std::size_t max_tokens = 64;
constexpr std::size_t max_series = 4096;

constexpr Keep tokens_keep{.element = &json::leaf, .max_elements = max_tokens};

constexpr std::array source_fields{
    Field{.name = "url", .keep = &json::leaf},
    Field{.name = "retrieved", .keep = &json::leaf}};
constexpr Keep source_keep{.fields = source_fields, .unknown_names = true};
constexpr Keep sources_keep{.element = &source_keep,
                            .max_elements = max_sources};

// Every datum token names a member of `datums`.
constexpr auto datum_fields = [] {
  const auto& all = core::Enumerators<core::VerticalDatum>::values;
  std::array<Field, std::tuple_size_v<std::remove_cvref_t<decltype(all)>>>
      fields{};
  std::ranges::transform(all, fields.begin(), [](core::VerticalDatum d) {
    return Field{.name = core::to_string(d), .keep = &json::leaf};
  });
  return fields;
}();
constexpr Keep datums_keep{.fields = datum_fields, .unknown_names = true};

constexpr std::array coops_fields{
    Field{.name = "observed", .keep = &tokens_keep},
    Field{.name = "met", .keep = &tokens_keep},
    Field{.name = "air_gap", .keep = &json::leaf},
    Field{.name = "predictions", .keep = &json::leaf},
    Field{.name = "datums_offered", .keep = &tokens_keep},
    Field{.name = "datums", .keep = &datums_keep}};
constexpr Keep coops_keep{.fields = coops_fields, .unknown_names = true};

constexpr Keep series_list_keep{.element = &json::usgs_series_keep,
                                .max_elements = max_series};
constexpr std::array usgs_fields{
    Field{.name = "series", .keep = &series_list_keep}};
constexpr Keep usgs_keep{.fields = usgs_fields, .unknown_names = true};

constexpr std::array ndbc_fields{
    Field{.name = "owner", .keep = &json::leaf},
    Field{.name = "program", .keep = &json::leaf},
    Field{.name = "platform_type", .keep = &json::leaf},
    Field{.name = "elevation_m", .keep = &json::leaf}};
constexpr Keep ndbc_keep{.fields = ndbc_fields, .unknown_names = true};

constexpr const Keep& keep_of(Coops /*provider*/) { return coops_keep; }
constexpr const Keep& keep_of(Usgs /*provider*/) { return usgs_keep; }
constexpr const Keep& keep_of(Ndbc /*provider*/) { return ndbc_keep; }
template <core::PlainGauge P>
constexpr const Keep& keep_of(P /*provider*/) {
  return json::gauge_block_keep;
}

// The members every station has, then the block of each provider.
constexpr auto station_fields =
    []<class... P>(core::TypeList<P...> /*providers*/) {
      return std::array{
          Field{.name = "id", .keep = &json::leaf},
          Field{.name = "name", .keep = &json::leaf},
          Field{.name = "lon", .keep = &json::leaf},
          Field{.name = "lat", .keep = &json::leaf},
          Field{.name = "first", .keep = &json::leaf},
          Field{.name = "last", .keep = &json::leaf},
          Field{.name = tokens::block_name<P>(), .keep = &keep_of(P{})}...};
    }(CatalogProviders{});
constexpr Keep station_keep{.fields = station_fields, .unknown_names = true};
constexpr Keep stations_keep{.element = &station_keep};

constexpr std::array document_fields{
    Field{.name = "format", .keep = &json::leaf},
    Field{.name = "version", .keep = &json::leaf},
    Field{.name = "provider", .keep = &json::leaf},
    Field{.name = "generated", .keep = &json::leaf},
    Field{.name = "sources", .keep = &sources_keep},
    Field{.name = "stations", .keep = &stations_keep, .streamed = true}};
constexpr Keep document_keep{.fields = document_fields, .unknown_names = true};

// What a station costs against ReadLimits::max_elements (as a CO-OPS list
// station, core-design.md section 5), and each USGS series besides.
constexpr std::size_t elements_per_station = 16;

// One decoded station of whichever provider its block names.
using AnyEntry =
    core::apply_types<core::map_types<CatalogProviders, CatalogEntry>,
                      std::variant>;

class CatalogDecoder : public json::Decoder {
 public:
  using json::Decoder::Decoder;

  // A set of tokens: each a string, none repeated. An unknown token is
  // recorded (`<path>[]=<token>`) and left out.
  template <class E, std::size_t N>
  [[nodiscard]] Decoded<core::EnumSet<E>> set_of(
      const Value& array, const std::array<tokens::TokenRow<E>, N>& rows,
      std::string_view path) {
    return set_by(
        array, [&](std::string_view t) { return tokens::value_of(rows, t); },
        path);
  }

  template <class Lookup>
  [[nodiscard]] auto set_by(const Value& array, Lookup lookup,
                            std::string_view path)
      -> Decoded<core::EnumSet<typename std::invoke_result_t<
          Lookup, std::string_view>::value_type>> {
    using E =
        typename std::invoke_result_t<Lookup, std::string_view>::value_type;
    const auto elements = array_of(array);
    if (not elements) {
      return std::unexpected{elements.error()};
    }
    core::EnumSet<E> set;
    std::set<std::string_view> seen;
    for (const Value& element : **elements) {
      const auto token = string_of(element);
      if (not token) {
        return std::unexpected{token.error()};
      }
      if (not seen.insert(*token).second) {
        return std::unexpected{fault(ParseErrc::bad_member, element)};
      }
      if (const std::optional<E> value = lookup(*token)) {
        set.insert(*value);
      } else {
        unknowns().add(std::string{path} + "[]=" + detail::subject_of(*token),
                       element.offset);
      }
    }
    return set;
  }

  // ---- the provider blocks ----

  [[nodiscard]] Decoded<core::Capabilities<Coops>> coops_of(
      const Value& block) {
    if (auto o = object_of(block); not o) {
      return std::unexpected{std::move(o).error()};
    }
    note_unknown(block, coops_keep, "stations[].coops");
    core::Capabilities<Coops> caps;
    if (const Value* v = json::member(block, "observed")) {
      auto set =
          set_of(*v, tokens::observed_tokens, "stations[].coops.observed");
      if (not set) {
        return std::unexpected{std::move(set).error()};
      }
      caps.observed = *set;
    }
    if (const Value* v = json::member(block, "met")) {
      auto set = set_of(*v, tokens::met_tokens, "stations[].coops.met");
      if (not set) {
        return std::unexpected{std::move(set).error()};
      }
      caps.met = *set;
    }
    if (const Value* v = json::member(block, "air_gap")) {
      auto b = bool_of(*v);
      if (not b) {
        return std::unexpected{std::move(b).error()};
      }
      caps.air_gap = *b;
    }
    if (const Value* v = json::member(block, "predictions")) {
      auto token = string_of(*v);
      if (not token) {
        return std::unexpected{std::move(token).error()};
      }
      if (const auto p = tokens::value_of(tokens::predictions_tokens, *token)) {
        caps.predictions = *p;
      } else {
        unknowns().add(
            "stations[].coops.predictions=" + detail::subject_of(*token),
            v->offset);
      }
    }
    if (const Value* v = json::member(block, "datums_offered")) {
      auto set =
          set_by(*v, tokens::coops_datum_of, "stations[].coops.datums_offered");
      if (not set) {
        return std::unexpected{std::move(set).error()};
      }
      caps.datums_offered = *set;
    }
    if (const Value* v = json::member(block, "datums")) {
      auto table = datums_of(*v);
      if (not table) {
        return std::unexpected{std::move(table).error()};
      }
      caps.datums = *std::move(table);
    }
    return caps;
  }

  // Heights in meters above MSL, by datum token; MSL itself, if listed, is 0.
  [[nodiscard]] Decoded<core::DatumTable> datums_of(const Value& object) {
    const auto members = object_of(object);
    if (not members) {
      return std::unexpected{members.error()};
    }
    note_unknown(object, datums_keep, "stations[].coops.datums");
    std::vector<core::DatumHeight> rows;
    for (const json::Member& m : **members) {
      const auto datum = tokens::vertical_datum_of(m.name);
      if (not datum) {
        continue;  // unknown: noted above
      }
      const auto metres = number_of(m.value);
      if (not metres) {
        return std::unexpected{metres.error()};
      }
      // MSL is the pivot: exactly 0 as written, not 0 once rounded.
      if (*datum == core::VerticalDatum::msl and *metres != 0.0) {
        return std::unexpected{fault(ParseErrc::out_of_range, m.value)};
      }
      const core::Length height =
          tokens::canonical(core::Length::in(*metres, core::LengthUnit::meter));
      rows.push_back({.datum = *datum, .height = height});
    }
    auto table = core::DatumTable::from_heights(core::VerticalDatum::msl, rows);
    if (not table) {  // unreachable: unique, finite, MSL 0
      return std::unexpected{fault(ParseErrc::out_of_range, object)};
    }
    return *table;
  }

  // The series, and how many there are (against the element limit).
  [[nodiscard]] Decoded<core::Capabilities<Usgs>> usgs_of(
      const Value& block, std::string_view station_id) {
    if (auto o = object_of(block); not o) {
      return std::unexpected{std::move(o).error()};
    }
    note_unknown(block, usgs_keep, "stations[].usgs");
    const Value* list = json::member(block, "series");
    if (list == nullptr) {
      return core::Capabilities<Usgs>{};
    }
    const auto rows = array_of(*list);
    if (not rows) {
      return std::unexpected{rows.error()};
    }
    auto series = core::traverse(**rows, [this](const Value& row) {
      return usgs_series_of(row, "stations[].usgs.series[]");
    });
    if (not series) {
      return std::unexpected{std::move(series).error()};
    }
    auto set = core::usgs::SeriesSet::make(*std::move(series));
    if (not set) {
      return std::unexpected{
          Fault{.offset = list->offset,
                .error = Error{detail::format_error(
                    FormatErrc::inconsistent_metadata,
                    std::string{station_id} + ": " + "series " +
                        std::string{set.error().id.view()} + " repeated")}}};
    }
    return core::Capabilities<Usgs>{.series = *std::move(set)};
  }

  [[nodiscard]] Decoded<core::Capabilities<Ndbc>> ndbc_of(const Value& block) {
    if (auto o = object_of(block); not o) {
      return std::unexpected{std::move(o).error()};
    }
    note_unknown(block, ndbc_keep, "stations[].ndbc");
    auto owner = optional_text(block, "owner");
    if (not owner) {
      return std::unexpected{std::move(owner).error()};
    }
    auto program = optional_text(block, "program");
    if (not program) {
      return std::unexpected{std::move(program).error()};
    }
    auto platform = optional_text(block, "platform_type");
    if (not platform) {
      return std::unexpected{std::move(platform).error()};
    }
    std::optional<core::Length> elevation;
    if (const Value* v = json::member(block, "elevation_m")) {
      auto metres = number_of(*v);
      if (not metres) {
        return std::unexpected{std::move(metres).error()};
      }
      elevation =
          tokens::canonical(core::Length::in(*metres, core::LengthUnit::meter));
    }
    return core::Capabilities<Ndbc>{.owner = *std::move(owner),
                                    .program = *std::move(program),
                                    .platform_type = *std::move(platform),
                                    .elevation = elevation};
  }

  // ---- a station ----

  // nullopt for a station that says nothing this reader knows.
  [[nodiscard]] Decoded<std::optional<AnyEntry>> station_of(
      const Value& station) {
    if (auto o = object_of(station); not o) {
      return std::unexpected{std::move(o).error()};
    }
    note_unknown(station, station_keep, "stations[]");
    // Exactly one provider block: it says which provider's station this is.
    // One lookup per kind (a find_if would repeat the winner's lookup).
    const Value* block = nullptr;
    std::optional<tokens::CatalogKind> which;
    for (const tokens::CatalogKind kind : tokens::every_kind) {
      const Value* v = json::member(station, tokens::block_name(kind));
      if (v == nullptr) {
        continue;
      }
      if (block != nullptr) {
        return std::unexpected{
            fault(ParseErrc::bad_member, std::max(v->offset, block->offset))};
      }
      block = v;
      which = kind;
    }
    if (block == nullptr or not which) {
      return std::unexpected{fault(ParseErrc::bad_member, station)};
    }
    return std::visit(
        [&]<class P>(P /*provider*/) { return entry_of<P>(station, *block); },
        *which);
  }

 private:
  // The provider's block (the station id names a USGS station's series
  // errors).
  [[nodiscard]] Decoded<core::Capabilities<Coops>> caps_of(
      Coops /*provider*/, const Value& block, std::string_view /*id*/) {
    return coops_of(block);
  }
  [[nodiscard]] Decoded<core::Capabilities<Usgs>> caps_of(Usgs /*provider*/,
                                                          const Value& block,
                                                          std::string_view id) {
    return usgs_of(block, id);
  }
  [[nodiscard]] Decoded<core::Capabilities<Ndbc>> caps_of(
      Ndbc /*provider*/, const Value& block, std::string_view /*id*/) {
    return ndbc_of(block);
  }
  // nullopt for a gauge that a later version says in words of its own.
  template <core::PlainGauge P>
  [[nodiscard]] Decoded<std::optional<core::Capabilities<P>>> caps_of(
      P /*provider*/, const Value& block, std::string_view /*id*/) {
    return json::gauge_block_of(
               *this, block, P::source,
               std::string{"stations[]."}.append(tokens::block_name<P>()))
        // Moved from, which clang-tidy does not see in a template.
        // NOLINTBEGIN(performance-unnecessary-value-param)
        .transform([](std::optional<detail::GaugeBlock> read) {
          return std::move(read).transform([](detail::GaugeBlock gauge) {
            return core::Capabilities<P>{.type = gauge.type,
                                         .credit = std::move(gauge.credit),
                                         .series = std::move(gauge.series)};
          });
        });
    // NOLINTEND(performance-unnecessary-value-param)
  }

  // As caps_of: nullopt for a station that is left out.
  template <class P>
  [[nodiscard]] Decoded<std::optional<AnyEntry>> entry_of(const Value& station,
                                                          const Value& block) {
    const auto id_value = required(station, "id");
    if (not id_value) {
      return std::unexpected{id_value.error()};
    }
    const auto raw = string_of(**id_value);
    if (not raw) {
      return std::unexpected{raw.error()};
    }
    // The id exactly as the provider's canonical form spells it.
    const auto id = core::StationId<P>::make(*raw);
    if (not id or id->value() != *raw) {
      return std::unexpected{fault(ParseErrc::bad_member, **id_value)};
    }
    auto name = required(station, "name").and_then([&](const Value* v) {
      return text_of(*v);
    });
    if (not name) {
      return std::unexpected{std::move(name).error()};
    }
    auto location = location_of(station);
    if (not location) {
      return std::unexpected{std::move(location).error()};
    }
    auto validity = validity_of(station);
    if (not validity) {
      return std::unexpected{std::move(validity).error()};
    }
    Decoded<std::optional<core::Capabilities<P>>> caps =
        caps_of(P{}, block, id->value());
    if (not caps) {
      return std::unexpected{std::move(caps).error()};
    }
    if (not *caps) {
      return std::nullopt;
    }
    return AnyEntry{CatalogEntry<P>{.station = {.id = *id,
                                                .name = *std::move(name),
                                                .location = *location,
                                                .validity = *validity},
                                    .caps = **std::move(caps)}};
  }

  [[nodiscard]] Decoded<core::Location> location_of(
      const Value& station) const {
    const auto lon_value = required(station, "lon");
    if (not lon_value) {
      return std::unexpected{lon_value.error()};
    }
    const auto lat_value = required(station, "lat");
    if (not lat_value) {
      return std::unexpected{lat_value.error()};
    }
    const auto lon = number_of(**lon_value);
    if (not lon) {
      return std::unexpected{lon.error()};
    }
    const auto lat = number_of(**lat_value);
    if (not lat) {
      return std::unexpected{lat.error()};
    }
    const auto location = core::Location::make({.lat = *lat, .lon = *lon});
    if (not location) {
      const Value& at =
          location.error() == core::LocationError::latitude_out_of_range
              ? **lat_value
              : **lon_value;
      return std::unexpected{fault(ParseErrc::out_of_range, at)};
    }
    return tokens::canonical(*location);
  }
};

// ---- the document
// ------------------------------------------------------------

// What a station costs against ReadLimits::max_elements: its share, and
// each of its series.
std::size_t cost_of(const Value& station) {
  return std::transform_reduce(
      tokens::every_kind.begin(), tokens::every_kind.end(),
      elements_per_station, std::plus<>{}, [&](tokens::CatalogKind kind) {
        const Value* const block =
            json::member(station, tokens::block_name(kind));
        const Value* const series =
            block != nullptr ? json::member(*block, "series") : nullptr;
        const json::Array* const rows =
            series != nullptr ? json::as_array(*series) : nullptr;
        return rows != nullptr ? rows->size() : std::size_t{0};
      });
}

template <class P>
std::expected<StationCatalog, Error> make_catalog(
    CatalogHeader header, std::vector<CatalogEntry<P>> entries) {
  auto catalog = Catalog<P>::make(std::move(header), std::move(entries));
  if (not catalog) {
    return detail::fail(
        detail::format_error(FormatErrc::duplicate_station_id,
                             std::string{catalog.error().id.value()}));
  }
  return StationCatalog{*std::move(catalog)};
}

// One provider's stations decoded so far, and where the first of them is.
template <class P>
struct Bucket {
  std::vector<CatalogEntry<P>> entries;
  std::optional<std::size_t> first;
};

// The stations decoded while the body streams by, by provider, and the
// first failure (kept for after the format and version are known).
class Stations {
 public:
  // Decodes one element of the stations array; an error only past the
  // element limit.
  std::expected<void, Error> add(CatalogDecoder& decoder, std::string_view text,
                                 const Value& element, const ReadContext& ctx) {
    elements_ += cost_of(element);
    if (elements_ > ctx.limits.max_elements) {
      return detail::fail(ParseError::make(
          ParseErrc::too_large, detail::where_of(text, element.offset),
          std::to_string(elements_) + " elements, limit " +
              std::to_string(ctx.limits.max_elements)));
    }
    if (fault_) {
      return {};
    }
    auto entry = decoder.station_of(element);
    if (not entry) {
      fault_ = std::move(entry).error();
      return {};
    }
    if (not *entry) {
      return {};
    }
    std::visit(
        [&]<class P>(CatalogEntry<P>& e) {
          auto& bucket = std::get<Bucket<P>>(buckets_);
          bucket.first = bucket.first.value_or(element.offset);
          bucket.entries.push_back(std::move(e));
        },
        **entry);
    return {};
  }

  [[nodiscard]] const std::optional<Fault>& fault() const noexcept {
    return fault_;
  }

  // Where the first station of a provider other than `kind`'s is.
  [[nodiscard]] std::optional<std::size_t> first_of_another(
      tokens::CatalogKind kind) const {
    return std::visit(
        [this]<class P>(P /*provider*/) {
          std::optional<std::size_t> first;
          const auto take = [&first]<class Q>(const Bucket<Q>& bucket) {
            // if constexpr: a plain `if` on the type test is MSVC C4127.
            if constexpr (not std::is_same_v<Q, P>) {
              if (bucket.first) {
                first = std::min(first.value_or(*bucket.first), *bucket.first);
              }
            }
          };
          std::apply([&take](const auto&... b) { (take(b), ...); }, buckets_);
          return first;
        },
        kind);
  }

  // The catalog of `kind`'s stations.
  [[nodiscard]] std::expected<StationCatalog, Error> catalog(
      tokens::CatalogKind kind, CatalogHeader header) && {
    return std::visit(
        [&]<class P>(P /*provider*/) {
          return make_catalog(std::move(header),
                              std::move(std::get<Bucket<P>>(buckets_).entries));
        },
        kind);
  }

 private:
  core::apply_types<core::map_types<CatalogProviders, Bucket>, std::tuple>
      buckets_;
  std::optional<Fault> fault_;
  std::size_t elements_ = 0;
};

// The provider the file names: a catalog provider. A token core does not
// know is a network added after this reader (a minor change, decision 115):
// FormatError unknown_provider, which says so by name, where a source core
// knows that has no catalog (harmonics) is bad_member.
Decoded<tokens::CatalogKind> provider_of(CatalogDecoder& d, const Value& root) {
  return d.required(root, "provider").and_then([&](const Value* v) {
    return d.string_of(*v).and_then(
        [&](std::string_view s) -> Decoded<tokens::CatalogKind> {
          const auto source = core::parse_served_source(s);
          if (not source and not s.empty()) {
            return std::unexpected{Fault{
                .offset = v->offset,
                .error = detail::format_error(FormatErrc::unknown_provider,
                                              detail::subject_of(s))}};
          }
          const auto kind = source ? tokens::kind_of(*source) : std::nullopt;
          if (not kind) {
            return std::unexpected{d.fault(ParseErrc::bad_member, *v)};
          }
          return *kind;
        });
  });
}

// Whether the fault is unknown_provider: the file is of a network this
// reader does not know, so nothing else in it can be judged.
bool unknown_provider(const Fault& fault) {
  const auto* format = std::get_if<FormatError>(&fault.error);
  return format != nullptr and format->code == FormatErrc::unknown_provider;
}

Decoded<CatalogHeader> header_of(CatalogDecoder& d, const Value& root) {
  auto generated = d.required(root, "generated").and_then([&](const Value* v) {
    return d.timestamp_of(*v);
  });
  if (not generated) {
    return std::unexpected{std::move(generated).error()};
  }
  const auto list = d.required(root, "sources").and_then([&](const Value* v) {
    return d.array_of(*v);
  });
  if (not list) {
    return std::unexpected{list.error()};
  }
  auto sources = core::traverse(
      **list, [&d](const Value& source) -> Decoded<CatalogSource> {
        if (auto o = d.object_of(source); not o) {
          return std::unexpected{std::move(o).error()};
        }
        d.note_unknown(source, source_keep, "sources[]");
        auto url = d.required(source, "url").and_then([&](const Value* v) {
          return d.text_of(*v);
        });
        if (not url) {
          return std::unexpected{std::move(url).error()};
        }
        auto retrieved =
            d.required(source, "retrieved").and_then([&](const Value* v) {
              return d.timestamp_of(*v);
            });
        if (not retrieved) {
          return std::unexpected{std::move(retrieved).error()};
        }
        return CatalogSource{.url = *std::move(url), .retrieved = *retrieved};
      });
  if (not sources) {
    return std::unexpected{std::move(sources).error()};
  }
  return CatalogHeader{.generated = *generated, .sources = *std::move(sources)};
}

// The members of the header, and the first value the format refuses in
// document order: the header's, the first station failure, a station of
// another provider, and (unless the file is of a newer minor) the first
// unknown member or token.
struct Header {
  tokens::CatalogKind provider;
  CatalogHeader header;
};

Decoded<Header> judge(CatalogDecoder& d, const Value& root,
                      const Stations& stations, bool newer) {
  std::vector<Fault> faults;
  d.note_unknown(root, document_keep, "");
  const auto provider = provider_of(d, root);
  if (not provider and unknown_provider(provider.error())) {
    return std::unexpected{provider.error()};
  }
  if (not provider) {
    faults.push_back(provider.error());
  } else if (const auto other = stations.first_of_another(*provider)) {
    faults.push_back(d.fault(ParseErrc::bad_member, *other));
  }
  auto header = header_of(d, root);
  if (not header) {
    faults.push_back(header.error());
  }
  const Value* list = json::member(root, "stations");
  if (list == nullptr or json::as_array(*list) == nullptr) {
    faults.push_back(
        d.fault(ParseErrc::bad_member, list == nullptr ? root : *list));
  }
  if (stations.fault()) {
    faults.push_back(*stations.fault());
  }
  if (const auto unknown = d.unknowns().first(); unknown and not newer) {
    faults.push_back(d.fault(ParseErrc::bad_member, *unknown));
  }
  if (not faults.empty()) {
    return std::unexpected{
        std::ranges::min(faults, std::less<>{}, &Fault::offset)};
  }
  return Header{.provider = *provider, .header = *std::move(header)};
}

// `generated` no more than catalog_clock_tolerance after `now`.
std::expected<void, Error> check_clock(const StationCatalog& catalog,
                                       core::Time now) {
  const core::Time generated =
      std::visit([](const auto& c) { return c.header().generated; }, catalog);
  if (generated - now > catalog_clock_tolerance) {
    std::string when;
    detail::json_text::append_timestamp(when, generated);
    return detail::fail(detail::format_error(FormatErrc::future_dated,
                                             when.substr(1, when.size() - 2)));
  }
  return {};
}

// The catalog in `text`, its `generated` checked against `now` when there
// is one: a snapshot is read without a clock (decision 44).
std::expected<Read<StationCatalog>, Error> parse_catalog_text(
    std::string_view text, std::optional<core::Time> now,
    const ReadContext& ctx) {
  CatalogDecoder decoder{text};
  Stations stations;
  const json::OnElement on_station =
      [&](std::size_t /*index*/,
          const Value& element) -> std::expected<void, Error> {
    return stations.add(decoder, text, element, ctx);
  };
  const auto document = json::parse(text, document_keep, ctx, on_station);
  if (not document) {
    return std::unexpected{document.error()};
  }
  const auto version =
      json::identify(document->root, catalog_format, catalog_major);
  if (not version) {
    return std::unexpected{version.error()};
  }
  const bool newer = version->minor > catalog_minor;
  auto header = judge(decoder, document->root, stations, newer);
  if (not header) {
    return std::unexpected{std::move(header).error().error};
  }
  auto catalog =
      std::move(stations).catalog(header->provider, std::move(header->header));
  if (not catalog) {
    return std::unexpected{std::move(catalog).error()};
  }
  if (now) {
    if (auto clock = check_clock(*catalog, *now); not clock) {
      return std::unexpected{std::move(clock).error()};
    }
  }
  std::vector<Warning> warnings;
  if (newer) {
    warnings.push_back({.code = WarningCode::minor_newer,
                        .subject = std::to_string(version->major) + "." +
                                   std::to_string(version->minor)});
    decoder.unknowns().report(warnings);
  }
  return Read<StationCatalog>{.value = *std::move(catalog),
                              .warnings = std::move(warnings)};
}

}  // namespace

std::expected<Read<StationCatalog>, Error> parse_station_catalog(
    std::string_view text, core::Time now, const ReadContext& ctx) {
  return parse_catalog_text(text, now, ctx);
}

std::expected<Read<StationCatalog>, Error> parse_station_snapshot(
    std::span<const std::byte> compressed, const ReadContext& ctx) {
  const std::uintmax_t cap =
      std::min(ctx.limits.max_text_bytes, max_snapshot_bytes);
  return gunzip(compressed, cap, ctx.stop)
      .transform_error(gunzip_error)
      .and_then([&ctx](const std::string& text) {
        return parse_catalog_text(text, std::nullopt, ctx);
      });
}

std::expected<Read<StationCatalog>, Error> read_station_catalog(
    const std::filesystem::path& path, core::Time now, const ReadContext& ctx) {
  const auto bytes = read_text_file(path, ctx);
  if (not bytes) {
    return std::unexpected{bytes.error()};
  }
  return parse_station_catalog(*bytes, now, ctx);
}

}  // namespace mov::io
