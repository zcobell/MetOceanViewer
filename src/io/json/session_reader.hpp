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
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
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
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_settings.hpp"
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

namespace mov::io::detail::session {

namespace limits = session_limits;
using core::LengthUnit;
using json::Decoded;
using json::Fault;
using json::Field;
using json::Keep;
using json::leaf;
using json::Value;

// The layers of the file, for what names one by its place there. It keeps a
// view: the layers must outlive it.
class LayerPlaces {
 public:
  explicit LayerPlaces(std::span<const LayerPart> layers) : layers_{layers} {
    std::ranges::transform(layers, std::back_inserter(kept_),
                           [n = std::size_t{0}](const LayerPart& part) mutable {
                             return part.layer ? std::optional{LayerIndex{n++}}
                                               : std::nullopt;
                           });
  }

  [[nodiscard]] std::size_t size() const noexcept { return layers_.size(); }
  [[nodiscard]] const LayerLines& lines(LayerInFile layer) const {
    return layers_[std::to_underlying(layer)].lines;
  }
  // The layer's place among those that are kept; nullopt when it is left out.
  [[nodiscard]] std::optional<LayerIndex> kept(LayerInFile layer) const {
    return kept_[std::to_underlying(layer)];
  }
  [[nodiscard]] std::optional<LayerStation> kept(
      const StationInFile& place) const {
    return kept(place.layer).transform([&place](LayerIndex layer) {
      return LayerStation{.layer = layer, .station = place.station};
    });
  }
  // The stations of a layer that is kept; nullptr for one of marks, or left
  // out.
  [[nodiscard]] const StationsDraft* stations(LayerInFile layer) const {
    const auto& draft = layers_[std::to_underlying(layer)].layer;
    return draft ? std::get_if<StationsDraft>(&draft->data) : nullptr;
  }

 private:
  std::span<const LayerPart> layers_;
  std::vector<std::optional<LayerIndex>> kept_;
};

// Compare as the file has it, what is left out included.
struct CompareDraft {
  // nullopt for one that is not known.
  std::optional<core::QueryRange> range{};
  // nullopt when nothing is left of it.
  std::optional<SessionCompare> compare{};
  std::array<bool, SessionCompare::slots> named{};
};

// Decodes the values of one line. A Fault that means less than damage leaves
// out the part it is in: `if_readable`.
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
  // The fault of an object that is one of several, told by the names of its
  // members, and has none of theirs: a word that is not known when `keep` does
  // not name all it has, as a later version's alternative.
  [[nodiscard]] Fault no_alternative(const Value& v, const Keep& keep) const;

  // Checks that `v` is an object, and notes what `keep` does not name.
  [[nodiscard]] Decoded<void> opened(const Value& v, const Keep& keep,
                                     std::string_view path) {
    note_unknown(v, keep, path);
    return object_of(v).transform([](const json::Object* /*members*/) {});
  }

  // nullopt for a part that is sound and that this reader cannot use: one with
  // a word that is not known, when the file is newer, or of a network that is
  // not built. Else the fault.
  template <class T>
  [[nodiscard]] Decoded<std::optional<T>> if_readable(Decoded<T> part) const {
    if (part) {
      return std::optional<T>{*std::move(part)};
    }
    const Fault::Means means = part.error().means;
    if (means == Fault::Means::network_not_built or
        (newer_ and means == Fault::Means::unknown_word)) {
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
  [[nodiscard]] Decoded<core::SeriesMeta> meta_in(
      const Value& v, std::string_view path, std::vector<Warning>& warnings);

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
  // A network whose stations a session can hold. The others of the format
  // are Fault::Means::network_not_built, and not noted as unknown.
  using Network = core::apply_types<core::AppNetworks, std::variant>;
  [[nodiscard]] Decoded<Network> network_of(const Value& v,
                                            std::string_view path);
  [[nodiscard]] Decoded<DatumPickedBy> datum_by_in(const Value& v,
                                                   std::string_view path);
  // An absent `product` is a station of which nothing was picked, and the
  // members that go with one are not there either.
  [[nodiscard]] Decoded<void> none_of(
      const Value& v, std::initializer_list<std::string_view> names) const;
  [[nodiscard]] Decoded<CoopsPick> coops_pick_in(const Value& v,
                                                 std::string_view path);
  [[nodiscard]] Decoded<core::usgs::ByParameter> parameter_in(
      const Value& v) const;
  [[nodiscard]] Decoded<NetworkChoice> choice_in(core::provider::Coops /*of*/,
                                                 const Value& v,
                                                 std::string_view path);
  [[nodiscard]] Decoded<NetworkChoice> choice_in(core::provider::Usgs /*of*/,
                                                 const Value& v,
                                                 std::string_view path);
  [[nodiscard]] Decoded<NetworkChoice> choice_in(core::provider::Ndbc /*of*/,
                                                 const Value& v,
                                                 std::string_view path);
  // The network that an open object names, for `decode(provider)`.
  template <class F>
  [[nodiscard]] auto by_network(const Value& v, std::string_view path, F decode)
      -> std::invoke_result_t<F&, core::provider::Coops> {
    const Value* const network = json::member(v, "network");
    if (network == nullptr) {
      return std::unexpected{no_alternative(v, pick_keep)};
    }
    return none_of(v, {"layer", "station", "mark"})
        .and_then([&] {
          return network_of(*network, std::string{path} + ".network");
        })
        .and_then([&](Network network_named) {
          return std::visit(decode, network_named);
        });
  }

  // A layer of the file that a value names, of stations or of marks.
  template <class NotThis>
  [[nodiscard]] Decoded<LayerInFile> layer_place_of(
      const Value& n, const LayerPlaces& layers) const {
    return index_of(n, layers.size())
        .and_then([&](std::size_t l) -> Decoded<LayerInFile> {
          if (std::holds_alternative<NotThis>(layers.lines(LayerInFile{l}))) {
            return std::unexpected{fault(ParseErrc::out_of_range, n)};
          }
          return LayerInFile{l};
        });
  }
  // The station of a layer that an object names.
  [[nodiscard]] Decoded<StationInFile> place_in(
      const Value& v, const LayerPlaces& layers) const;

  // A station of a network or a layer, or nullopt for one that is left out.
  [[nodiscard]] Decoded<std::optional<StationPick>> pick_of(
      const Value& v, std::string_view path, const LayerPlaces& layers);

  // The text of the member `name`, for a warning; empty without one.
  [[nodiscard]] static std::string subject_in(const Value& v,
                                              std::string_view name);
  // What a warning calls a station that is left out.
  [[nodiscard]] static std::string subject_of_pick(const Value& v);

  // ---- layers ----

  [[nodiscard]] Decoded<SessionColor> color_of(const Value& v);
  [[nodiscard]] Decoded<core::ColumnStatement> stated_of(const Value& v);
  // The file does not say the unit of `add`: column_of does.
  [[nodiscard]] Decoded<core::ColumnShift> shift_of(const Value& v);
  // A column of a layer: as the file had it, and its settings.
  struct ColumnDraft {
    core::SeriesMeta meta;
    core::ColumnSettings settings;
  };
  [[nodiscard]] Decoded<ColumnDraft> column_of(const Value& v,
                                               std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<core::NativePoint> native_of(const Value& v);
  [[nodiscard]] Decoded<std::optional<core::DataSource>> source_of(
      const Value& v);
  [[nodiscard]] Decoded<core::FileStation> file_station_of(const Value& v);
  // nullopt for a layer whose settings do not fit its columns, which is left
  // out: `warnings` tell so, and call the layer `name`.
  [[nodiscard]] Decoded<std::optional<StationsDraft>> stations_of(
      const Value& v, std::string_view name, std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<MarksDraft> marks_of(const Value& v);
  // nullopt as that of stations_of.
  [[nodiscard]] Decoded<std::optional<LayerDraft>> layer_of(
      const Value& v, std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<LayerLines> lines_of(const Value& layer) const;

  // ---- line 2 ----

  [[nodiscard]] Decoded<std::vector<LayerPart>> layers_of(
      const Value& v, std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<std::map<std::string, bool, std::less<>>> types_of(
      const Value& v) const;
  [[nodiscard]] Decoded<ManualPairs> pairs_of(const Value& v,
                                              const LayerPlaces& layers,
                                              std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<std::set<LayerIndex>> against_tide_of(
      const Value& v, const LayerPlaces& layers) const;
  [[nodiscard]] Decoded<SessionPairing> pairing_of(
      const Value& v, const LayerPlaces& layers,
      std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<std::optional<SessionMeasure>> measure_of(
      const Value& v, const LayerPlaces& layers);
  // The compared stations by slot, and the slots that the file names.
  struct Members {
    std::array<std::optional<ComparedStation>, SessionCompare::slots> stations;
    std::array<bool, SessionCompare::slots> named;
  };
  [[nodiscard]] Decoded<Members> members_of(const Value& v,
                                            const LayerPlaces& layers,
                                            std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<CompareDraft> compare_of(
      const Value& v, const LayerPlaces& layers,
      std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<SessionCamera> camera_of(const Value& v);
  [[nodiscard]] Decoded<std::optional<std::variant<StationPick, LayerMark>>>
  selected_of(const Value& v, const LayerPlaces& layers,
              std::vector<Warning>& warnings);
  // What is left of the look with `compare`; nullopt without a station.
  [[nodiscard]] Decoded<std::optional<CompareLook>> compare_look_of(
      const Value& v, const CompareDraft& compare);
  // `compare` is null for a file without one.
  [[nodiscard]] Decoded<SessionView> view_of(const Value& v,
                                             const LayerPlaces& layers,
                                             const CompareDraft* compare,
                                             std::vector<Warning>& warnings);
  [[nodiscard]] Decoded<SessionDisplay> display_of(const Value& v);
  struct WorkAndView {
    std::vector<LayerPart> layers;
    std::map<std::string, bool, std::less<>> types;
    SessionPairing pairing;
    std::optional<SessionCompare> compare;
    SessionView view;
  };
  [[nodiscard]] Decoded<WorkAndView> work_and_view_of(
      const Value& work, const Value& view, std::vector<Warning>& warnings);

  // ---- the other lines ----

  [[nodiscard]] Decoded<AnsweredStation> answered_in(
      core::provider::Coops /*of*/, const Value& station, const Value& answer);
  [[nodiscard]] Decoded<AnsweredStation> answered_in(
      core::provider::Usgs /*of*/, const Value& station, const Value& answer);
  [[nodiscard]] Decoded<AnsweredStation> answered_in(
      core::provider::Ndbc /*of*/, const Value& station, const Value& answer);
  [[nodiscard]] Decoded<core::ResolvedRange> resolved_range_in(const Value& v);
  [[nodiscard]] Decoded<AnswerDraft> answer_draft_of(
      const Value& v, std::vector<Warning>& warnings);
  // Makes the samples of the runs of `dry` dry.
  [[nodiscard]] Decoded<void> set_dry(const Value& dry,
                                      std::span<core::Sample> samples) const;
  [[nodiscard]] Decoded<std::vector<core::Sample>> samples_in(
      const Value& series) const;
  [[nodiscard]] Decoded<core::HighWaterMark> mark_of(const Value& v) const;

  bool newer_;
};

}  // namespace mov::io::detail::session
