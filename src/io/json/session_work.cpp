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

Decoded<std::vector<LayerPart>> Reader::layers_of(
    const Value& v, std::vector<Warning>& warnings) {
  std::size_t kept = 0;
  return list_of(v, [&](const Value& layer) -> Decoded<LayerPart> {
    if (auto ok = opened(layer, layer_keep, "work.layers[]"); not ok) {
      return std::unexpected{std::move(ok).error()};
    }
    const auto lines = lines_of(layer);
    if (not lines) {
      return std::unexpected{lines.error()};
    }
    std::optional<LayerDraft> draft;
    if (not std::holds_alternative<UnknownLines>(*lines)) {
      auto read = left_out_if_newer(layer_of(layer));
      if (not read) {
        return std::unexpected{std::move(read).error()};
      }
      draft = *std::move(read);
    }
    if (not draft) {
      const Value* const name = json::member(layer, "name");
      const std::string* const text =
          name != nullptr ? json::as_string(*name) : nullptr;
      warnings.push_back(
          {.code = WarningCode::session_layer_dropped,
           .subject = text != nullptr ? subject_of(*text) : std::string{}});
    }
    layers_.push_back({.lines = *lines,
                       .kept = draft ? std::optional{kept++} : std::nullopt});
    return LayerPart{.lines = *lines, .layer = std::move(draft)};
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

// nullopt for a pair of which one station is left out.
Decoded<std::optional<ManualPair>> Reader::pair_of(const Value& v) {
  constexpr std::string_view path{"work.pairing.manual[].with"};
  // "None" is a pair too.
  struct With {
    bool left_out;
    std::optional<SessionStation> station;
  };
  const auto with = [&](const Value& s) -> Decoded<With> {
    if (json::is_null(s)) {
      return With{.left_out = false, .station = std::nullopt};
    }
    return none_of(s, {"product", "interval", "datum", "datum_by", "parameter",
                       "sublocation", "column"})
        .and_then([&] { return pick_of(s, path); })
        .transform([](std::optional<StationPick> pick) {
          if (not pick) {
            return With{.left_out = true, .station = std::nullopt};
          }
          return With{
              .left_out = false,
              .station = std::visit(
                  core::Overloaded{
                      [](LayerStation place) { return SessionStation{place}; },
                      [](auto&& station) {
                        return SessionStation{std::move(station.id)};
                      }},
                  *std::move(pick))};
        });
  };
  return opened(v, pair_keep, "work.pairing.manual[]")
      .and_then([&] {
        return io::collect([&] { return place_in(v); },
                           [&] { return at(v, "with", with); });
      })
      .transform([](auto&& parts) -> std::optional<ManualPair> {
        auto& [place, other] = parts;
        if (not place or other.left_out) {
          return std::nullopt;
        }
        return ManualPair{.station = *place, .with = std::move(other.station)};
      });
}

Decoded<SessionPairing> Reader::pairing_of(const Value& v) {
  return opened(v, pairing_keep, "work.pairing")
      .and_then([&] {
        return io::collect(
            [&] {
              return at(v, "tolerance_m", [this](const Value& n) {
                return meters_of(n).and_then(
                    [&](core::Length tolerance) -> Decoded<core::Length> {
                      if (tolerance < core::Length{}) {
                        return std::unexpected{
                            fault(ParseErrc::out_of_range, n)};
                      }
                      return tolerance;
                    });
              });
            },
            [&] {
              return at(v, "manual", [this](const Value& list) {
                return list_of(list,
                               [this](const Value& p) { return pair_of(p); });
              });
            });
      })
      .transform([](auto&& parts) {
        auto& [tolerance, pairs] = parts;
        return SessionPairing{
            .tolerance = tolerance,
            .manual = core::filter_map(std::move(pairs), std::identity{})};
      });
}

// Observed for a measure that is not known, or whose layer is left out: what
// the application does when the layer goes.
Decoded<SessionMeasure> Reader::measure_of(const Value& v) {
  enum class Of : std::uint8_t { model, model_minus_observed };
  constexpr std::string_view path{"work.compare.measure"};
  return opened(v, measure_keep, path)
      .and_then([&]() -> Decoded<std::optional<SessionMeasure>> {
        return left_out_if_newer(
                   at(v, "of",
                      [&](const Value& s) {
                        return token_of(
                            s, std::string{path} + ".of",
                            [](std::string_view word)
                                -> std::optional<
                                    std::variant<SeriesMeasure, Of>> {
                              if (word == model_token) {
                                return Of::model;
                              }
                              if (word == model_minus_observed_token) {
                                return Of::model_minus_observed;
                              }
                              return catalog::value_of(measure_tokens, word)
                                  .transform([](SeriesMeasure m) {
                                    return std::variant<SeriesMeasure, Of>{m};
                                  });
                            });
                      }))
            .and_then([&](const auto& of)
                          -> Decoded<std::optional<SessionMeasure>> {
              if (not of) {
                return std::optional<SessionMeasure>{};
              }
              if (const auto* const own = std::get_if<SeriesMeasure>(&*of)) {
                return none_of(v, {"layer"}).transform([own] {
                  return std::optional{SessionMeasure{*own}};
                });
              }
              const bool minus = std::get<Of>(*of) == Of::model_minus_observed;
              return at(v, "layer",
                        [this](const Value& n) {
                          return index_of(n, layers_.size())
                              .and_then(
                                  [&](std::size_t l) -> Decoded<std::size_t> {
                                    if (std::holds_alternative<MarkLine>(
                                            layers_[l].lines)) {
                                      return std::unexpected{
                                          fault(ParseErrc::out_of_range, n)};
                                    }
                                    return l;
                                  });
                        })
                  .transform([&](std::size_t l) {
                    return layers_[l].kept.transform(
                        [minus](std::size_t kept) -> SessionMeasure {
                          if (minus) {
                            return ModelMinusObserved{.layer = kept};
                          }
                          return ModelMeasure{.layer = kept};
                        });
                  });
            });
      })
      .transform([](const std::optional<SessionMeasure>& measure) {
        return measure.value_or(SessionMeasure{SeriesMeasure::observed});
      });
}

Decoded<SessionCompare> Reader::compare_of(const Value& v,
                                           std::vector<Warning>& warnings) {
  struct Member {
    std::size_t slot;
    std::optional<ComparedStation> station;
  };
  struct Members {
    std::array<std::optional<ComparedStation>, SessionCompare::slots> stations;
    // The slots that the file names, those left out included.
    std::array<bool, SessionCompare::slots> named;
  };
  const auto slot_of = [this](const Value& n) {
    return index_of(n, SessionCompare::slots);
  };
  const auto member_of = [&](const Value& m) {
    return opened(m, member_keep, "work.compare.members[]")
        .and_then([&] {
          return io::collect(
              [&] { return at(m, "slot", slot_of); },
              [&] {
                return at(m, "shown",
                          [this](const Value& b) { return bool_of(b); });
              },
              [&] {
                return at(m, "station", [&](const Value& s) {
                  return pick_of(s, "work.compare.members[].station");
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
          return Member{.slot = slot,
                        .station = std::move(station).transform(
                            [shown](StationPick&& pick) {
                              return ComparedStation{.station = std::move(pick),
                                                     .shown = shown};
                            })};
        });
  };
  const auto members_of = [&](const Value& list) {
    return list_of(list, member_of)
        .and_then([&](std::vector<Member> members) -> Decoded<Members> {
          std::ranges::sort(members, {}, &Member::slot);
          if (std::ranges::adjacent_find(members, {}, &Member::slot) !=
              members.end()) {
            return std::unexpected{fault(ParseErrc::bad_member, list)};
          }
          Members places{};
          for (Member& member : members) {
            places.named.at(member.slot) = true;
            places.stations.at(member.slot) = std::move(member.station);
          }
          return places;
        });
  };
  return opened(v, compare_keep, "work.compare")
      .and_then([&] {
        return io::collect(
            [&] {
              return at(v, "range", [this](const Value& r) {
                return range_of(r, "work.compare.range");
              });
            },
            [&] {
              return at(v, "at", [this](const Value& r) {
                return bounds_of(r, "work.compare.at");
              });
            },
            [&] {
              return at(v, "measure",
                        [this](const Value& m) { return measure_of(m); });
            },
            [&] { return at(v, "members", members_of); },
            [&] { return if_there(v, "highlighted", slot_of); });
      })
      .and_then([&](auto&& parts) -> Decoded<SessionCompare> {
        auto& [range, at_time, measure, members, highlighted] = parts;
        if (highlighted and not members.named.at(*highlighted)) {
          return std::unexpected{
              fault(ParseErrc::out_of_range, *json::member(v, "highlighted"))};
        }
        const bool is_there =
            highlighted and members.stations.at(*highlighted).has_value();
        return SessionCompare{
            .range = range,
            .at = at_time,
            .measure = measure,
            .members = std::move(members.stations),
            .highlighted = is_there ? highlighted : std::nullopt};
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

Decoded<SessionView> Reader::view_of(const Value& v,
                                     std::vector<Warning>& warnings) {
  using Selected = std::variant<StationPick, LayerMark>;
  const auto selected =
      [&](const Value& s) -> Decoded<std::optional<Selected>> {
    auto read = [&]() -> Decoded<std::optional<Selected>> {
      const Value* const mark = json::member(s, "mark");
      if (mark == nullptr) {
        return pick_of(s, "view.selected")
            .transform([](std::optional<StationPick> pick) {
              return std::move(pick).transform(
                  [](StationPick&& p) { return Selected{std::move(p)}; });
            });
      }
      return opened(s, pick_keep, "view.selected")
          .and_then([&] {
            return none_of(
                s, {"network", "id", "product", "interval", "datum", "datum_by",
                    "parameter", "sublocation", "column", "station"});
          })
          .and_then([&] {
            return at(s, "layer", [this](const Value& n) {
              return index_of(n, layers_.size())
                  .and_then([&](std::size_t l) -> Decoded<std::size_t> {
                    if (std::holds_alternative<SeriesLines>(layers_[l].lines)) {
                      return std::unexpected{fault(ParseErrc::out_of_range, n)};
                    }
                    return l;
                  });
            });
          })
          .and_then([&](std::size_t l) {
            return index_of(*mark, limits::marks).transform([&](std::size_t m) {
              return layers_[l].kept.transform([m](std::size_t kept) {
                return Selected{LayerMark{.layer = kept, .mark = m}};
              });
            });
          });
    }();
    if (read and not*read) {
      warnings.push_back({.code = WarningCode::session_selection_dropped,
                          .subject = subject_of_pick(s)});
    }
    return read;
  };
  return opened(v, view_keep, "view")
      .and_then([&] {
        return io::collect(
            [&] {
              return at(v, "camera",
                        [this](const Value& c) { return camera_of(c); });
            },
            [&] {
              return at(v, "range", [this](const Value& r) {
                return range_of(r, "view.range");
              });
            },
            [&] { return if_there(v, "selected", selected); },
            [&] {
              return if_there(v, "window", [this](const Value& r) {
                return bounds_of(r, "view.window");
              });
            },
            [&] {
              return at(v, "comparing",
                        [this](const Value& b) { return bool_of(b); });
            });
      })
      .transform([](auto&& parts) {
        auto& [camera, range, chosen, window, comparing] = parts;
        return SessionView{.camera = camera,
                           .range = range,
                           .selected = std::move(chosen).value_or(std::nullopt),
                           .window = window,
                           .comparing = comparing};
      });
}

Decoded<SessionDisplay> Reader::display_of(const Value& v) {
  return opened(v, display_keep, "display")
      .and_then([&] {
        return io::collect(
            [&] {
              return at(v, "units", [this](const Value& s) {
                // For information only: any other is metric.
                return left_out_if_newer(
                           token_of(s, "display.units", unit_tokens))
                    .transform([](std::optional<core::UnitSystem> units) {
                      return units.value_or(core::UnitSystem::metric);
                    });
              });
            },
            [&] {
              return at(v, "zone",
                        [this](const Value& s) { return name_of(s); });
            });
      })
      .transform([](auto&& parts) {
        auto& [units, zone] = parts;
        return SessionDisplay{.units = units, .zone = std::move(zone)};
      });
}

Decoded<HeaderDraft> Reader::header_of(const Value& root,
                                       std::vector<Warning>& warnings) {
  const auto work = [&](const Value& v) {
    return opened(v, work_keep, "work").and_then([&] {
      // The layers first: the others name them.
      return io::collect(
          [&] {
            return at(v, "layers", [&](const Value& list) {
              return layers_of(list, warnings);
            });
          },
          [&] {
            return at(v, "types",
                      [this](const Value& o) { return types_of(o); });
          },
          [&] {
            return at(v, "pairing",
                      [this](const Value& o) { return pairing_of(o); });
          },
          [&] {
            return if_there(v, "compare", [&](const Value& o) {
              return compare_of(o, warnings);
            });
          });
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
            [&] { return at(root, "work", work); },
            [&] {
              return at(root, "view",
                        [&](const Value& o) { return view_of(o, warnings); });
            });
      })
      .transform([](auto&& parts) {
        auto& [application, saved, display, made, view] = parts;
        auto& [layers, types, pairing, compare] = made;
        return HeaderDraft{
            .application = std::move(application),
            .saved = std::chrono::floor<std::chrono::seconds>(saved),
            .display = std::move(display),
            .layers = std::move(layers),
            .types = std::move(types),
            .pairing = std::move(pairing),
            .compare = std::move(compare),
            .view = std::move(view)};
      });
}

}  // namespace mov::io::detail::session
