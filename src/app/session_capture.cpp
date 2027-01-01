// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/session_capture.hpp"

#include <QString>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/compare.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/windows.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/hwm_content.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/session.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/type_visibility.hpp"

namespace mov::app {

namespace {

using Slots = view::CompareSlot;

[[nodiscard]] bool has_member(const CompareSet& set) {
  return std::ranges::any_of(
      set.members(),
      [](const std::optional<Member>& member) { return member.has_value(); });
}

/// Compare's range as it was asked for; before the first station has started,
/// the one that it will start with.
[[nodiscard]] core::QueryRange compared_range(const SessionParts& parts) {
  const CompareRange* const range = parts.compare.data().range();
  return range != nullptr ? asked_of(*range) : parts.query.request().range;
}

[[nodiscard]] std::optional<view::CompareWork> compare_of(
    const SessionParts& parts) {
  if (not has_member(parts.compare.set())) {
    return std::nullopt;
  }
  view::CompareWork work{.range = compared_range(parts),
                         .measure = parts.compare.measure()};
  std::ranges::transform(parts.compare.set().members(), work.members.begin(),
                         [](const std::optional<Member>& member) {
                           return member.transform([](const Member& m) {
                             return view::ComparedWork{
                                 .choice = view::saved_choice(m.choice),
                                 .shown = m.shown};
                           });
                         });
  return work;
}

using SelectedWork = std::variant<view::SavedChoice, view::HwmRef>;

[[nodiscard]] std::optional<SelectedWork> selected_of(
    const SessionParts& parts) {
  if (const auto mark = parts.selection.mark()) {
    return SelectedWork{*mark};
  }
  return view::question_of(parts.query.request())
      .transform([](view::Question asked) {
        return SelectedWork{std::move(asked.choice)};
      });
}

/// The window of Details' chart, when it is not all of it.
[[nodiscard]] std::optional<core::TimeRange> window_of(const Chart& chart) {
  return chart.viewport().and_then([](const view::Viewport& shown) {
    return shown.window() == shown.span() ? std::nullopt
                                          : std::optional{shown.window()};
  });
}

[[nodiscard]] std::optional<view::CompareLook> compare_look_of(
    const SessionParts& parts) {
  const CompareSet& set = parts.compare.set();
  if (not has_member(set)) {
    return std::nullopt;
  }
  const CompareRange* const compared = parts.compare.data().range();
  return view::CompareLook{
      .at = compared != nullptr ? instants_of(*compared) : std::nullopt,
      .highlighted = set.highlighted().and_then(
          [&set](MemberId id) { return set.slot_of(id); }),
      .comparing = parts.compare.panel().comparing()};
}

[[nodiscard]] view::SessionLook look_of(const SessionParts& parts) {
  return {.camera = parts.camera.position(),
          .range = parts.query.request().range,
          .selected = selected_of(parts),
          .window = window_of(*parts.details.chart()),
          .compare = compare_look_of(parts),
          .picked_datum = parts.query.picked_datum()};
}

/// All of the session but its answers.
[[nodiscard]] view::SessionState state_without_answers(
    const SessionParts& parts, const view::TypeStates& types) {
  const PairChoices pairs = parts.pairs.choices();
  return {.layers = core::to_vector(parts.layers.layers() |
                                    std::views::transform(&state_of)),
          .types = view::with_shown(types, parts.networks.shown()),
          .pairing = {.tolerance = pairs.tolerance,
                      .manual = pairs.manual,
                      .against_tide = pairs.against_tide},
          .compare = compare_of(parts),
          .look = look_of(parts),
          .answers = {}};
}

// ---- The answers ----

/// Where a session keeps a network's data: stations, and what is shown there.
struct Place {
  /// More than one where it is not known yet which station it will be.
  std::vector<view::StationRef> stations;
  /// Null while nothing of a network is shown there.
  const FetchedArrival* arrival;
};

/// The network's answer that `state` shows; null for a file's series, and for
/// any other state.
template <class State>
[[nodiscard]] const FetchedArrival* arrival_in(const State& state) {
  const auto* const ready = std::get_if<Ready>(&state);
  return ready != nullptr ? std::get_if<FetchedArrival>(&ready->arrival)
                          : nullptr;
}

[[nodiscard]] std::optional<Place> member_place(
    const SessionParts& parts, const std::optional<Member>& member) {
  if (not member) {
    return std::nullopt;
  }
  const MemberState* const state = parts.compare.data().state(member->id);
  return Place{.stations = {view::station_of(member->choice)},
               .arrival = state != nullptr ? arrival_in(*state) : nullptr};
}

/// The stations that can stand beside `run`: the partner for each of its
/// quantities, or every station of a saved answer while a station list that
/// decides it is still to come.
[[nodiscard]] std::vector<view::StationRef> gauges_beside(
    const SessionParts& parts, const view::ProjectStationRef& run) {
  const ProjectLayer* const layer = parts.layers.find(run.layer);
  const StationLayer* const stations =
      layer != nullptr ? stations_of(*layer) : nullptr;
  if (stations == nullptr) {
    return {};
  }
  const std::vector<view::Pairing> pairings = core::filter_map(
      view::compared_quantities(stations->adjusted()),
      [&](const core::QuantityId& quantity) {
        return view::pairing_of(parts.pairs.inputs(), run, quantity);
      });
  if (std::ranges::any_of(pairings, [](const view::Pairing& pairing) {
        return std::holds_alternative<view::Undecided>(pairing);
      })) {
    return core::to_vector(
        parts.answers.good() |
        std::views::transform([](const view::KeptAnswer& answer) {
          return view::station_of(view::from_saved(answer->asked().choice));
        }));
  }
  return core::filter_map(pairings, [](const view::Pairing& pairing) {
    const auto* const paired = std::get_if<view::Paired>(&pairing);
    return paired != nullptr ? std::optional{paired->station} : std::nullopt;
  });
}

/// The selected station's, the compared ones', and that of the gauge beside a
/// selected run.
[[nodiscard]] std::vector<Place> places_in(const SessionParts& parts) {
  std::vector<Place> places;
  const std::optional<view::StationRef> selected = parts.selection.station();
  if (selected) {
    places.push_back({.stations = {*selected},
                      .arrival = arrival_in(parts.details.state())});
  }
  std::ranges::move(
      core::filter_map(parts.compare.set().members(),
                       [&parts](const std::optional<Member>& member) {
                         return member_place(parts, member);
                       }),
      std::back_inserter(places));
  if (const auto* const run =
          selected ? std::get_if<view::ProjectStationRef>(&*selected)
                   : nullptr) {
    places.push_back({.stations = gauges_beside(parts, *run),
                      .arrival = parts.comparison.gauge_arrival()});
  }
  return places;
}

/// The saved answers of the stations of `places` that show nothing.
[[nodiscard]] std::vector<view::KeptAnswer> kept_answers(
    const SessionParts& parts, const std::vector<Place>& places) {
  const auto is_wanted = [&places](const view::KeptAnswer& answer) {
    const view::StationRef station =
        view::station_of(view::from_saved(answer->asked().choice));
    return std::ranges::any_of(places, [&station](const Place& place) {
      return place.arrival == nullptr and
             std::ranges::contains(place.stations, station);
    });
  };
  return core::to_vector(parts.answers.good() | std::views::filter(is_wanted));
}

/// `arrival` with its station's name and place; nullopt when nobody knows the
/// place, without which a session cannot show the station.
[[nodiscard]] std::optional<ShownAnswer> with_place(
    const SessionParts& parts, const FetchedArrival& arrival) {
  const StationFacts facts = facts_of({.catalogs = parts.networks,
                                       .projects = parts.layers,
                                       .answers = &parts.answers},
                                      arrival.station);
  return facts.at.transform([&](const core::Location& at) {
    return ShownAnswer{.arrival = arrival,
                       .name = core::StationText::make(facts.name.toStdString())
                                   .value_or(core::StationText{}),
                       .location = at};
  });
}

}  // namespace

view::LayerState state_of(const ProjectLayer& layer) {
  using Content = std::variant<view::StationsLayer, view::MarksLayer>;
  constexpr core::Overloaded content_of{
      [](const StationLayer& stations) -> Content {
        const StationContent& file = *stations.data();
        return view::StationsLayer{
            .set = stations.set(),
            .data = {
                .kind = file.kind,
                .table =
                    core::Shared<core::StationTable>::of(file.table).value()}};
      },
      [](const HwmLayer& marks) -> Content {
        const core::Shared<HwmData>& data = marks.data();
        return view::MarksLayer{
            .set = {.classes = marks.classes(), .plot = marks.plot_settings()},
            // The content within the data, which it keeps.
            .data = core::Shared<view::HwmContent>::of(
                        {data.pointer(), &data->content})
                        .value()};
      }};
  return {.id = layer.id,
          .name = layer.name.toStdString(),
          .source = layer.source,
          .shown = layer.shown,
          .content = std::visit(content_of, layer.content)};
}

WorkNow work_now(const SessionParts& parts, const view::TypeStates& types) {
  WorkNow now{.work = view::work_of(state_without_answers(parts, types)),
              .stays = {}};
  std::ranges::transform(
      parts.compare.set().members(), now.stays.begin(),
      [](const std::optional<Member>& member) {
        return member.transform([](const Member& m) { return m.id; });
      });
  return now;
}

bool is_same_work(const WorkNow& before, const WorkNow& after) {
  view::SessionWork then = before.work;
  if (then.compare and after.work.compare) {
    // A loop: slots, in four lists.
    for (std::size_t slot = 0; slot < Slots::count; ++slot) {
      auto& was = then.compare->members[slot];
      const auto& is = after.work.compare->members[slot];
      if (was and is and before.stays[slot] == after.stays[slot]) {
        was->choice = is->choice;
      }
    }
  }
  return then == after.work;
}

CapturedSession capture_session(const SessionParts& parts,
                                const SessionExtras& extras) {
  const std::vector<Place> places = places_in(parts);
  view::SessionState state = state_without_answers(parts, extras.types);
  if (extras.window) {
    state.look.window = extras.window;
  }
  return {.state = std::move(state),
          .shown = core::filter_map(
              places,
              [&parts](const Place& place) -> std::optional<ShownAnswer> {
                return place.arrival != nullptr
                           ? with_place(parts, *place.arrival)
                           : std::nullopt;
              }),
          .kept = kept_answers(parts, places)};
}

view::SessionState completed(CapturedSession captured) {
  std::vector<view::KeptAnswer>& answers = captured.state.answers;
  // A loop, as the one below: the first of equals stays, and there are few.
  for (const ShownAnswer& shown : captured.shown) {
    const auto answer = view::KeptAnswer::of(
        saved_answer(shown.arrival, shown.name, shown.location));
    // Details and Compare can show one question over different instants.
    const bool there =
        answer and
        std::ranges::any_of(answers, [&answer](const view::KeptAnswer& kept) {
          return kept->asked() == (*answer)->asked() and
                 kept->parts().range == (*answer)->parts().range;
        });
    if (answer and not there) {
      answers.push_back(*answer);
    }
  }
  std::ranges::copy_if(
      captured.kept, std::back_inserter(answers),
      [shown = core::to_vector(answers)](const view::KeptAnswer& kept) {
        return std::ranges::none_of(shown,
                                    [&kept](const view::KeptAnswer& other) {
                                      return other->asked() == kept->asked();
                                    });
      });
  return std::move(captured.state);
}

}  // namespace mov::app
