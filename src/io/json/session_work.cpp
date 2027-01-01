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
#include <set>
#include <string>
#include <string_view>
#include <tuple>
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

Decoded<std::vector<LayerPart>> Reader::layers_of(
    const Value& v, std::vector<Warning>& warnings) {
  return list_of(v, [&](const Value& layer) -> Decoded<LayerPart> {
    if (auto ok = opened(layer, layer_keep, "work.layers[]"); not ok) {
      return std::unexpected{std::move(ok).error()};
    }
    const auto lines = lines_of(layer);
    if (not lines) {
      return std::unexpected{lines.error()};
    }
    // None for one with a word that is not known, and none in it for one whose
    // settings do not fit.
    std::optional<std::optional<LayerDraft>> draft;
    if (not std::holds_alternative<UnknownLines>(*lines)) {
      auto read = left_out_if_newer(layer_of(layer, warnings));
      if (not read) {
        return std::unexpected{std::move(read).error()};
      }
      draft = *std::move(read);
    }
    if (not draft) {
      warnings.push_back({.code = WarningCode::session_layer_dropped,
                          .subject = subject_in(layer, "name")});
    }
    return LayerPart{.lines = *lines,
                     .layer = std::move(draft).value_or(std::nullopt)};
  });
}

Decoded<std::map<std::string, bool, std::less<>>> Reader::types_of(
    const Value& v) const {
  return object_of(v)
      .and_then([this](const json::Object* members) {
        return core::traverse(
            *members,
            [this](const json::Member& m)
                -> Decoded<std::pair<const std::string, bool>> {
              if (m.name.size() > limits::string_bytes) {
                return std::unexpected{
                    fault(ParseErrc::too_large, m.key_offset)};
              }
              if (not core::StationText::make(m.name)) {
                return std::unexpected{
                    fault(ParseErrc::bad_member, m.key_offset)};
              }
              return bool_of(m.value).transform([&m](bool shown) {
                return std::pair<const std::string, bool>{m.name, shown};
              });
            });
      })
      .transform([](const auto& shown) {
        return std::map<std::string, bool, std::less<>>(shown.begin(),
                                                        shown.end());
      });
}

Decoded<ManualPairs> Reader::pairs_of(const Value& v, const LayerPlaces& layers,
                                      std::vector<Warning>& warnings) {
  // The partner, or "None"; nullopt for one that is left out.
  using With = std::optional<SessionStation>;
  struct Pair {
    LayerStation station;
    With with;
  };
  // A pair by the place in the file, and what is kept of it.
  struct Row {
    StationInFile in_file;
    std::optional<Pair> kept;
  };
  // A partner is what was observed: not the station itself, nor a run's.
  const auto check_layer_partner = [&](const Value& s,
                                       StationInFile of) -> Decoded<void> {
    if (json::member(s, "layer") == nullptr) {
      return {};
    }
    return place_in(s, layers).and_then(
        [&](const StationInFile& place) -> Decoded<void> {
          const StationsDraft* const layer = layers.stations(place.layer);
          if (place == of or
              (layer != nullptr and layer->role == SessionRole::model)) {
            return std::unexpected{fault(ParseErrc::bad_member, s)};
          }
          return {};
        });
  };
  const auto with_of = [&](const Value& s,
                           StationInFile of) -> Decoded<std::optional<With>> {
    if (json::is_null(s)) {
      return std::optional{With{}};
    }
    return none_of(s, {"product", "interval", "datum", "datum_by", "parameter",
                       "sublocation", "column"})
        .and_then([&] { return check_layer_partner(s, of); })
        .and_then(
            [&] { return pick_of(s, "work.pairing.manual[].with", layers); })
        .transform([](const std::optional<StationPick>& pick) {
          return pick.transform(
              [](const StationPick& p) { return With{station_of(p)}; });
        });
  };
  const auto kept_of = [&](StationInFile in_file,
                           std::optional<With> with) -> std::optional<Pair> {
    const StationsDraft* const layer = layers.stations(in_file.layer);
    if (layer == nullptr) {
      return std::nullopt;  // it went with its layer
    }
    if (not with) {
      warnings.push_back(
          {.code = WarningCode::session_pair_dropped,
           .subject = std::string{
               layer->stations[in_file.station.value()].id.view()}});
      return std::nullopt;
    }
    return layers.kept(in_file).transform([&](const LayerStation& station) {
      return Pair{.station = station, .with = *std::move(with)};
    });
  };
  const auto row_of = [&](const Value& row) {
    return opened(row, pair_keep, "work.pairing.manual[]")
        .and_then([&] { return place_in(row, layers); })
        .and_then([&](const StationInFile& in_file) {
          return at(row, "with",
                    [&](const Value& s) { return with_of(s, in_file); })
              .transform([&](std::optional<With> with) {
                return Row{.in_file = in_file,
                           .kept = kept_of(in_file, std::move(with))};
              });
        });
  };
  return list_of(v, row_of).and_then(
      [&](std::vector<Row> rows) -> Decoded<ManualPairs> {
        std::ranges::sort(rows, {}, &Row::in_file);
        if (std::ranges::adjacent_find(rows, {}, &Row::in_file) != rows.end()) {
          return std::unexpected{fault(ParseErrc::bad_member, v)};
        }
        ManualPairs pairs;
        for (Pair& pair : core::filter_map(std::move(rows), &Row::kept)) {
          pairs.emplace_hint(pairs.end(), pair.station, std::move(pair.with));
        }
        return pairs;
      });
}

// A run that is left out takes its word with it.
Decoded<std::set<LayerIndex>> Reader::against_tide_of(
    const Value& v, const LayerPlaces& layers) const {
  const auto run_of = [&](const Value& n) {
    return layer_place_of<MarkLine>(n, layers).and_then(
        [&](LayerInFile l) -> Decoded<LayerInFile> {
          const StationsDraft* const layer = layers.stations(l);
          if (layer != nullptr and layer->role != SessionRole::model) {
            return std::unexpected{fault(ParseErrc::bad_member, n)};
          }
          return l;
        });
  };
  return list_of(v, run_of).and_then(
      [&](std::vector<LayerInFile> runs) -> Decoded<std::set<LayerIndex>> {
        std::ranges::sort(runs);
        if (std::ranges::adjacent_find(runs) != runs.end()) {
          return std::unexpected{fault(ParseErrc::bad_member, v)};
        }
        const std::vector<LayerIndex> kept = core::filter_map(
            runs, [&layers](LayerInFile l) { return layers.kept(l); });
        return std::set<LayerIndex>{kept.begin(), kept.end()};
      });
}

Decoded<SessionPairing> Reader::pairing_of(const Value& v,
                                           const LayerPlaces& layers,
                                           std::vector<Warning>& warnings) {
  return opened(v, pairing_keep, "work.pairing")
      .and_then([&] {
        return io::collect(
            [&] {
              return if_there(v, "tolerance_m", [this](const Value& n) {
                return integer_of(n, 1, limits::tolerance)
                    .transform([](std::int64_t meters) {
                      return static_cast<std::int32_t>(meters);
                    });
              });
            },
            [&] {
              return at(v, "manual", [&](const Value& list) {
                return pairs_of(list, layers, warnings);
              });
            },
            [&] {
              return if_there(v, "against_tide", [&](const Value& list) {
                return against_tide_of(list, layers);
              });
            });
      })
      .transform([](auto&& parts) {
        auto& [tolerance, pairs, against_tide] = parts;
        return SessionPairing{
            .tolerance = tolerance,
            .manual = std::move(pairs),
            .against_tide =
                std::move(against_tide).value_or(std::set<LayerIndex>{})};
      });
}

// nullopt for a measure that is not known, or whose layer is left out.
Decoded<std::optional<SessionMeasure>> Reader::measure_of(
    const Value& v, const LayerPlaces& layers) {
  enum class Of : std::uint8_t { model, model_minus_observed };
  using Word = std::variant<SeriesMeasure, Of>;
  constexpr std::string_view path{"work.compare.measure"};
  const auto word = [](std::string_view text) -> std::optional<Word> {
    if (text == model_token) {
      return Of::model;
    }
    if (text == model_minus_observed_token) {
      return Of::model_minus_observed;
    }
    return catalog::value_of(measure_tokens, text)
        .transform([](SeriesMeasure m) { return Word{m}; });
  };
  const auto measure =
      [&](const Word& of) -> Decoded<std::optional<SessionMeasure>> {
    if (const auto* const own = std::get_if<SeriesMeasure>(&of)) {
      return none_of(v, {"layer"}).transform([own] {
        return std::optional{SessionMeasure{*own}};
      });
    }
    const bool minus = std::get<Of>(of) == Of::model_minus_observed;
    return at(v, "layer",
              [&](const Value& n) {
                return layer_place_of<MarkLine>(n, layers);
              })
        .transform([&](LayerInFile l) {
          return layers.kept(l).transform(
              [minus](LayerIndex kept) -> SessionMeasure {
                if (minus) {
                  return ModelMinusObserved{.layer = kept};
                }
                return ModelMeasure{.layer = kept};
              });
        });
  };
  return opened(v, measure_keep, path)
      .and_then([&] {
        return left_out_if_newer(at(v, "of", [&](const Value& s) {
          return token_of(s, std::string{path} + ".of", word);
        }));
      })
      .and_then([&](const std::optional<Word>& of)
                    -> Decoded<std::optional<SessionMeasure>> {
        return of ? measure(*of) : std::optional<SessionMeasure>{};
      });
}

Decoded<Reader::Members> Reader::members_of(const Value& v,
                                            const LayerPlaces& layers,
                                            std::vector<Warning>& warnings) {
  struct Member {
    std::size_t slot;
    std::optional<ComparedStation> station;
  };
  const auto member_of = [&](const Value& m) {
    return opened(m, member_keep, "work.compare.members[]")
        .and_then([&] {
          return io::collect(
              [&] {
                return at(m, "slot", [this](const Value& n) {
                  return index_of(n, SessionCompare::slots);
                });
              },
              [&] {
                return at(m, "shown",
                          [this](const Value& b) { return bool_of(b); });
              },
              [&] {
                return at(m, "station", [&](const Value& s) {
                  return pick_of(s, "work.compare.members[].station", layers);
                });
              });
        })
        .transform([&](auto&& parts) {
          auto& [slot, shown, station] = parts;
          if (not station) {
            warnings.push_back(
                {.code = WarningCode::session_station_dropped,
                 .subject = subject_of_pick(*json::member(m, "station"))});
          }
          return Member{
              .slot = slot,
              .station = std::move(station).transform([&](StationPick&& pick) {
                return ComparedStation{.station = std::move(pick),
                                       .shown = shown};
              })};
        });
  };
  return list_of(v, member_of)
      .and_then([&](std::vector<Member> members) -> Decoded<Members> {
        std::ranges::sort(members, {}, &Member::slot);
        const bool twice = std::ranges::adjacent_find(
                               members, {}, &Member::slot) != members.end();
        if (members.empty() or twice) {
          return std::unexpected{fault(ParseErrc::bad_member, v)};
        }
        Members places{};
        for (Member& member : members) {
          places.named.at(member.slot) = true;
          places.stations.at(member.slot) = std::move(member.station);
        }
        if (is_station_twice(places.stations)) {
          return std::unexpected{fault(ParseErrc::bad_member, v)};
        }
        return places;
      });
}

Decoded<CompareDraft> Reader::compare_of(const Value& v,
                                         const LayerPlaces& layers,
                                         std::vector<Warning>& warnings) {
  // Observed for a measure that is not there: what the application does when
  // its layer goes.
  const auto measure = [&](const Value& m) {
    return measure_of(m, layers).transform(
        [&](const std::optional<SessionMeasure>& known) {
          if (not known) {
            warnings.push_back({.code = WarningCode::session_measure_replaced,
                                .subject = subject_in(m, "of")});
          }
          return known.value_or(SessionMeasure{SeriesMeasure::observed});
        });
  };
  const auto range_known = [this](const Value& r) {
    return left_out_if_newer(range_of(r, "work.compare.range"));
  };
  return opened(v, compare_keep, "work.compare")
      .and_then([&] {
        return io::collect([&] { return at(v, "range", range_known); },
                           [&] { return at(v, "measure", measure); },
                           [&] {
                             return at(v, "members", [&](const Value& list) {
                               return members_of(list, layers, warnings);
                             });
                           });
      })
      .transform([&](auto&& parts) {
        auto& [range, drawn, members] = parts;
        if (not range) {
          warnings.push_back({.code = WarningCode::session_compare_dropped});
        }
        CompareDraft draft{.range = range, .named = members.named};
        const bool is_left = std::ranges::any_of(
            members.stations, [](const auto& m) { return m.has_value(); });
        if (range and is_left) {
          draft.compare =
              SessionCompare{.range = *range,
                             .measure = drawn,
                             .members = std::move(members.stations)};
        }
        return draft;
      });
}

Decoded<SessionCamera> Reader::camera_of(const Value& v) {
  return opened(v, camera_keep, "view.camera")
      .and_then([&] {
        return io::collect([&] { return position_in(v); },
                           [&] {
                             return at(v, "zoom", [this](const Value& n) {
                               return number_of(n);
                             });
                           });
      })
      .transform([](const auto& parts) {
        const auto& [center, zoom] = parts;
        return SessionCamera{.center = center, .zoom = zoom};
      });
}

Decoded<std::optional<std::variant<StationPick, LayerMark>>>
Reader::selected_of(const Value& v, const LayerPlaces& layers,
                    std::vector<Warning>& warnings) {
  using Selected = std::variant<StationPick, LayerMark>;
  const auto mark_in = [&](const Value& mark) {
    return opened(v, pick_keep, "view.selected")
        .and_then([&] {
          return none_of(
              v, {"network", "id", "product", "interval", "datum", "datum_by",
                  "parameter", "sublocation", "column", "station"});
        })
        .and_then([&] {
          return at(v, "layer", [&](const Value& n) {
            return layer_place_of<SeriesLines>(n, layers);
          });
        })
        .and_then([&](LayerInFile l) {
          return index_of(mark, limits::marks).transform([&](std::size_t m) {
            return layers.kept(l).transform([m](LayerIndex kept) {
              return Selected{LayerMark{.layer = kept, .mark = m}};
            });
          });
        });
  };
  const Value* const mark = json::member(v, "mark");
  auto selected =
      mark != nullptr
          ? mark_in(*mark)
          : pick_of(v, "view.selected", layers)
                .transform([](std::optional<StationPick> pick) {
                  return std::move(pick).transform(
                      [](StationPick&& p) { return Selected{std::move(p)}; });
                });
  if (selected and not *selected) {
    warnings.push_back({.code = WarningCode::session_selection_dropped,
                        .subject = subject_of_pick(v)});
  }
  return selected;
}

Decoded<std::optional<CompareLook>> Reader::compare_look_of(
    const Value& v, const CompareDraft& compare) {
  // nullopt when the station of the slot is left out.
  const auto highlighted =
      [&](const Value& n) -> Decoded<std::optional<std::size_t>> {
    return index_of(n, SessionCompare::slots)
        .and_then([&](std::size_t slot) -> Decoded<std::optional<std::size_t>> {
          if (not compare.named.at(slot)) {
            return std::unexpected{fault(ParseErrc::out_of_range, n)};
          }
          const bool is_there =
              compare.compare and compare.compare->members.at(slot);
          return is_there ? std::optional{slot} : std::nullopt;
        });
  };
  // Of a range that is not known nobody can say what it was.
  const auto instants = [&](const Value& b) {
    return bounds_of(b, "view.compare.at")
        .and_then([&](const core::TimeRange& was) -> Decoded<core::TimeRange> {
          if (compare.range and
              not core::ResolvedRange::make(*compare.range, was)) {
            return std::unexpected{fault(ParseErrc::bad_member, b)};
          }
          return was;
        });
  };
  return opened(v, look_keep, "view.compare")
      .and_then([&] {
        return io::collect(
            [&] { return if_there(v, "at", instants); },
            [&] { return if_there(v, "highlighted", highlighted); },
            [&] {
              return at(v, "comparing",
                        [this](const Value& b) { return bool_of(b); });
            });
      })
      .transform([&compare](const auto& parts) {
        const auto& [was, slot, comparing] = parts;
        return compare.compare ? std::optional{CompareLook{
                                     .at = was,
                                     .highlighted = slot.value_or(std::nullopt),
                                     .comparing = comparing}}
                               : std::nullopt;
      });
}

Decoded<SessionView> Reader::view_of(const Value& v, const LayerPlaces& layers,
                                     const CompareDraft* compare,
                                     std::vector<Warning>& warnings) {
  const auto look = [&]() -> Decoded<std::optional<CompareLook>> {
    return compare != nullptr ? at(v, "compare",
                                   [&](const Value& o) {
                                     return compare_look_of(o, *compare);
                                   })
                              : none_of(v, {"compare"}).transform([] {
                                  return std::optional<CompareLook>{};
                                });
  };
  const auto range = [this](const Value& r) {
    return left_out_if_newer(range_of(r, "view.range"));
  };
  const auto datum = [this](const Value& s) {
    return left_out_if_newer(
        token_of(s, "view.picked_datum", catalog::coops_datum_of));
  };
  return opened(v, view_keep, "view")
      .and_then([&] {
        return io::collect(
            [&] {
              return at(v, "camera",
                        [this](const Value& c) { return camera_of(c); });
            },
            [&] { return if_there(v, "range", range); },
            [&] {
              return if_there(v, "selected", [&](const Value& s) {
                return selected_of(s, layers, warnings);
              });
            },
            [&] {
              return if_there(v, "window", [this](const Value& r) {
                return bounds_of(r, "view.window");
              });
            },
            look, [&] { return if_there(v, "picked_datum", datum); });
      })
      .transform([](auto&& parts) {
        auto& [camera, asked, chosen, window, compared, picked] = parts;
        return SessionView{.camera = camera,
                           .range = asked.value_or(std::nullopt),
                           .selected = std::move(chosen).value_or(std::nullopt),
                           .window = window,
                           .compare = compared,
                           .picked_datum = picked.value_or(std::nullopt)};
      });
}

Decoded<SessionDisplay> Reader::display_of(const Value& v) {
  const auto units = [this](const Value& s) {
    return left_out_if_newer(token_of(s, "display.units", unit_tokens));
  };
  return opened(v, display_keep, "display")
      .and_then([&] {
        return io::collect([&] { return if_there(v, "units", units); },
                           [&] {
                             return at(v, "zone", [this](const Value& s) {
                               return name_of(s);
                             });
                           });
      })
      .transform([](auto&& parts) {
        auto& [system, zone] = parts;
        return SessionDisplay{.units = system.value_or(std::nullopt),
                              .zone = std::move(zone)};
      });
}

// `work` and `view`: the layers first, for the others name them.
Decoded<Reader::WorkAndView> Reader::work_and_view_of(
    const Value& work, const Value& view, std::vector<Warning>& warnings) {
  const auto rest = [&](std::vector<LayerPart> parts) {
    const LayerPlaces layers{parts};
    return io::collect(
               [&] {
                 return at(work, "types",
                           [this](const Value& o) { return types_of(o); });
               },
               [&] {
                 return at(work, "pairing", [&](const Value& o) {
                   return pairing_of(o, layers, warnings);
                 });
               },
               [&] {
                 return if_there(work, "compare", [&](const Value& o) {
                   return compare_of(o, layers, warnings);
                 });
               })
        .and_then([&](auto&& made) {
          auto& [types, pairing, compared] = made;
          return view_of(view, layers, compared ? &*compared : nullptr,
                         warnings)
              .transform([&](SessionView&& looking) {
                return WorkAndView{.layers = std::move(parts),
                                   .types = std::move(types),
                                   .pairing = std::move(pairing),
                                   .compare = std::move(compared).and_then(
                                       [](CompareDraft&& draft) {
                                         return std::move(draft).compare;
                                       }),
                                   .view = std::move(looking)};
              });
        });
  };
  return opened(work, work_keep, "work")
      .and_then([&] {
        return at(work, "layers",
                  [&](const Value& list) { return layers_of(list, warnings); });
      })
      .and_then(rest);
}

Decoded<HeaderDraft> Reader::header_of(const Value& root,
                                       std::vector<Warning>& warnings) {
  const auto count = [this](const Value& n) {
    return integer_of(n, 0, std::numeric_limits<std::int64_t>::max())
        .and_then([&](std::int64_t answers) -> Decoded<std::size_t> {
          if (answers > std::int64_t{limits::answers}) {
            return std::unexpected{fault(ParseErrc::too_large, n)};
          }
          return static_cast<std::size_t>(answers);
        });
  };
  return opened(root, header_keep, "")
      .and_then([&] {
        return io::collect(
            [&] {
              return at(root, "application",
                        [this](const Value& s) { return name_of(s); });
            },
            [&] {
              return at(root, "saved",
                        [this](const Value& s) { return timestamp_of(s); });
            },
            [&] {
              return at(root, "display",
                        [this](const Value& o) { return display_of(o); });
            },
            [&] {
              return at(root, "work", [&](const Value& work) {
                return at(root, "view", [&](const Value& view) {
                  return work_and_view_of(work, view, warnings);
                });
              });
            },
            [&] { return at(root, "answers", count); });
      })
      .transform([](auto&& parts) {
        auto& [application, saved, display, made, answers] = parts;
        return HeaderDraft{
            .application = std::move(application),
            .saved = std::chrono::floor<std::chrono::seconds>(saved),
            .display = std::move(display),
            .layers = std::move(made.layers),
            .types = std::move(made.types),
            .pairing = std::move(made.pairing),
            .compare = std::move(made.compare),
            .view = std::move(made.view),
            .answers = answers};
      });
}

}  // namespace mov::io::detail::session
