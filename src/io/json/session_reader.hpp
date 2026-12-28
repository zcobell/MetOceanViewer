// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The parts of a session's lines. Private to src/io/json/.

#pragma once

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

namespace mov::io::detail::session {

namespace limits = session_limits;
using core::LengthUnit;
using json::Decoded;
using json::Fault;
using json::Field;
using json::Keep;
using json::leaf;
using json::Value;

// Where the layers of the file are among those that are kept, and how many
// stations each has.
struct LayerPlace {
  LayerLines lines;
  // nullopt: left out.
  std::optional<std::size_t> kept;
};

// Decodes the values of one line. A Fault that is an `unknown_word` leaves out
// the part it is in, when the file is newer: `left_out_if_newer`.
class Reader : public json::Decoder {
 public:
  Reader(std::string_view line, bool newer)
      : json::Decoder{line}, newer_{newer} {}

  // A line, or line 2 whole.

  [[nodiscard]] Decoded<HeaderDraft> header_of(const Value& root,
                                               std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<AnswerPart> answer_of(const Value& answer,
                                              std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<core::TimeAxis> axis_of(const Value& runs,
                                                MemoryBudget& budget) const;
  [[nodiscard]] Decoded<DataLine> series_line_of(const Value& series,
                                                 MemoryBudget& budget);
  [[nodiscard]] Decoded<DataLine> mark_line_of(const Value& marks,
                                               MemoryBudget& budget);

 private:
  template <class F>
  using Result = std::remove_cvref_t<std::invoke_result_t<F&, const Value&>>;

  // The member `name`, decoded by `decode`.
  template <class F>
  [[nodiscard]] Result<F> at(const Value& object, std::string_view name,
                             F decode) const {
    return required(object, name).and_then([&decode](const Value* v) {
      return std::invoke(decode, *v);
    });
  }
  // The same of a member that may be absent.
  template <class F>
  [[nodiscard]] auto if_there(const Value& object, std::string_view name,
                              F decode) const
      -> Decoded<std::optional<typename Result<F>::value_type>> {
    using T = typename Result<F>::value_type;
    const Value* const v = json::member(object, name);
    if (v == nullptr) {
      return std::optional<T>{};
    }
    return std::invoke(decode, *v).transform([](T value) {
      return std::optional<T>{std::move(value)};
    });
  }
  // Each element of the array `v`.
  template <class F>
  [[nodiscard]] auto list_of(const Value& v, F decode) const
      -> Decoded<std::vector<typename Result<F>::value_type>> {
    return array_of(v).and_then([&decode](const json::Array* elements) {
      return core::traverse(*elements, std::ref(decode));
    });
  }
  // Checks that `v` is an object, and notes what `keep` does not name.
  [[nodiscard]] Decoded<void> opened(const Value& v, const Keep& keep,
                                     std::string_view path) {
    note_unknown(v, keep, path);
    return object_of(v).transform([](const json::Object* /*members*/) {});
  }

  // A part whose word is not known: nullopt when the file is newer, else the
  // fault.
  template <class T>
  [[nodiscard]] Decoded<std::optional<T>> left_out_if_newer(
      Decoded<T> part) const {
    if (part) {
      return std::optional<T>{*std::move(part)};
    }
    if (newer_ and part.error().unknown_word) {
      return std::optional<T>{};
    }
    return std::unexpected{std::move(part).error()};
  }

  // ---- values ----

  [[nodiscard]] Decoded<std::string_view> word_of(const Value& v) const;
  [[nodiscard]] Decoded<core::StationText> name_of(const Value& v) const;

  // The value of a token by `lookup`; an unknown one is noted at `path`.
  template <class Lookup>
  [[nodiscard]] auto token_of(const Value& v, std::string_view path,
                              Lookup lookup)
      -> Decoded<typename std::invoke_result_t<Lookup&,
                                               std::string_view>::value_type> {
    using T =
        typename std::invoke_result_t<Lookup&, std::string_view>::value_type;
    return word_of(v).and_then([&](std::string_view word) -> Decoded<T> {
      if (const std::optional<T> value = std::invoke(lookup, word)) {
        return *value;
      }
      return std::unexpected{unknown_word(v, path, word)};
    });
  }
  template <class E, std::size_t N>
  [[nodiscard]] Decoded<E> token_of(
      const Value& v, std::string_view path,
      const std::array<catalog::TokenRow<E>, N>& rows) {
    return token_of(v, path, [&rows](std::string_view word) {
      return catalog::value_of(rows, word);
    });
  }
  [[nodiscard]] Fault unknown_word(const Value& v, std::string_view path,
                                   std::string_view word);

  [[nodiscard]] Decoded<std::int64_t> integer_of(const Value& v,
                                                 std::int64_t low,
                                                 std::int64_t high) const;
  // A place or a count below `end`.
  [[nodiscard]] Decoded<std::size_t> index_of(const Value& v,
                                              std::size_t end) const;
  [[nodiscard]] Decoded<std::chrono::milliseconds> ms_of(const Value& v) const;
  [[nodiscard]] Decoded<core::Time> time_of(const Value& v) const;
  [[nodiscard]] Decoded<core::Length> meters_of(const Value& v) const;
  [[nodiscard]] Decoded<core::Length> elevation_of(const Value& v) const;
  [[nodiscard]] Decoded<core::Location> location_of(const Value& lat,
                                                    const Value& lon) const;
  // `lat` and `lon` of an object.
  [[nodiscard]] Decoded<core::Location> position_in(const Value& v) const;

  [[nodiscard]] Decoded<core::TimeRange> bounds_of(const Value& v,
                                                   std::string_view path);
  [[nodiscard]] Decoded<core::TimeRange> between_in(const Value& v) const;
  [[nodiscard]] Decoded<core::QueryRange> range_of(const Value& v,
                                                   std::string_view path);

  // ---- what a column is ----

  [[nodiscard]] Decoded<core::VerticalDatum> datum_of(const Value& v,
                                                      std::string_view path);
  [[nodiscard]] Decoded<core::Unit> unit_text_of(const Value& v) const;
  [[nodiscard]] Decoded<core::QuantityId> quantity_in(const Value& v) const;
  // The metadata of a column that is open (its unknown members are noted).
  [[nodiscard]] Decoded<core::SeriesMeta> meta_in(const Value& v,
                                                  std::string_view path);

  // ---- stations ----

  template <core::Provider P>
  [[nodiscard]] Decoded<core::StationId<P>> id_in(const Value& v) const {
    return at(v, "id", [this](const Value& s) {
      return word_of(s).and_then(
          [&](std::string_view raw) -> Decoded<core::StationId<P>> {
            // Exactly as the network's canonical form spells it.
            auto id = core::StationId<P>::make(raw);
            if (not id or id->value() != raw) {
              return std::unexpected{fault(ParseErrc::bad_member, s)};
            }
            return *std::move(id);
          });
    });
  }
  // A network whose stations a session can hold.
  [[nodiscard]] Decoded<catalog::CatalogKind> network_of(const Value& v,
                                                         std::string_view path);
  [[nodiscard]] Decoded<DatumPickedBy> datum_by_in(const Value& v,
                                                   std::string_view path);
  // An absent `product` is a station of which nothing was picked, and the
  // members that go with one are not there either.
  [[nodiscard]] Decoded<void> none_of(
      const Value& v, std::initializer_list<std::string_view> names) const;
  [[nodiscard]] Decoded<CoopsPick> coops_pick_in(const Value& v,
                                                 std::string_view path);
  [[nodiscard]] Decoded<NetworkChoice> choice_in(core::provider::Coops /*of*/,
                                                 const Value& v,
                                                 std::string_view path);
  [[nodiscard]] Decoded<NetworkChoice> choice_in(core::provider::Usgs /*of*/,
                                                 const Value& v,
                                                 std::string_view path);
  [[nodiscard]] Decoded<NetworkChoice> choice_in(core::provider::Ndbc /*of*/,
                                                 const Value& v,
                                                 std::string_view path);
  // The station of a network that an open object names.
  [[nodiscard]] Decoded<NetworkChoice> choice_in(const Value& v,
                                                 std::string_view path);

  // A station of a layer: checked against the file, then named by the place
  // that it has among the kept layers; nullopt when its layer is left out.
  [[nodiscard]] Decoded<std::optional<LayerStation>> place_in(
      const Value& v) const;

  // A station of a network or a layer, or nullopt for one that is left out.
  [[nodiscard]] Decoded<std::optional<StationPick>> pick_of(
      const Value& v, std::string_view path);

  // What a warning calls a station that is left out.
  [[nodiscard]] static std::string subject_of_pick(const Value& v);

  // ---- layers ----

  [[nodiscard]] Decoded<SessionColor> color_of(const Value& v);
  [[nodiscard]] Decoded<ColumnStated> stated_of(const Value& v);
  [[nodiscard]] Decoded<core::Calibration> scale_of(const Value& v);
  [[nodiscard]] Decoded<std::variant<RaisedBy, RebasedBy, AddedTo>> shift_of(
      const Value& v);
  [[nodiscard]] Decoded<std::pair<core::SeriesMeta, SessionColumn>> column_of(
      const Value& v);
  [[nodiscard]] Decoded<core::NativePoint> native_of(const Value& v);
  [[nodiscard]] Decoded<std::optional<core::DataSource>> source_of(
      const Value& v);
  [[nodiscard]] Decoded<core::FileStation> file_station_of(const Value& v);
  [[nodiscard]] Decoded<StationsDraft> stations_of(const Value& v);
  [[nodiscard]] Decoded<MarksDraft> marks_of(const Value& v);
  [[nodiscard]] Decoded<LayerDraft> layer_of(const Value& v);
  [[nodiscard]] Decoded<LayerLines> lines_of(const Value& layer) const;

  // ---- line 2 ----

  [[nodiscard]] Decoded<std::vector<LayerPart>> layers_of(
      const Value& v, std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<std::map<std::string, bool, std::less<>>> types_of(
      const Value& v) const;
  [[nodiscard]] Decoded<std::optional<ManualPair>> pair_of(const Value& v);
  [[nodiscard]] Decoded<SessionPairing> pairing_of(const Value& v);
  [[nodiscard]] Decoded<SessionMeasure> measure_of(const Value& v);
  [[nodiscard]] Decoded<SessionCompare> compare_of(
      const Value& v, std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<SessionCamera> camera_of(const Value& v);
  [[nodiscard]] Decoded<SessionView> view_of(const Value& v,
                                             std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<SessionDisplay> display_of(const Value& v);

  // ---- the other lines ----

  [[nodiscard]] Decoded<AnswerDraft> answer_draft_of(const Value& v);
  [[nodiscard]] Decoded<std::vector<core::Sample>> samples_in(
      const Value& series) const;
  [[nodiscard]] Decoded<core::HighWaterMark> mark_of(const Value& v) const;

  bool newer_;
  std::vector<LayerPlace> layers_;
};

}  // namespace mov::io::detail::session
