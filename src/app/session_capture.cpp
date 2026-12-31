// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/session_capture.hpp"

#include <QString>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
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
#include "mov/view/saved_answer.hpp"
#include "mov/view/session.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/type_visibility.hpp"

namespace mov::app {

namespace {

using Slots = view::CompareSlot;

[[nodiscard]] view::LayerWork work_of(const ProjectLayer& layer) {
  using Settings = std::variant<view::StationSettings, view::MarksSettings>;
  return {.id = layer.id,
          .name = layer.name.toStdString(),
          .source = layer.source,
          .shown = layer.shown,
          .settings = std::visit(
              core::Overloaded{[](const StationLayer& stations) -> Settings {
                                 return stations.set();
                               },
                               [](const HwmLayer& marks) -> Settings {
                                 return view::MarksSettings{
                                     .classes = marks.classes(),
                                     .plot = marks.plot_settings()};
                               }},
              layer.content)};
}

[[nodiscard]] view::LayerData data_of(const ProjectLayer& layer) {
  return std::visit(
      core::Overloaded{
          [](const StationLayer& stations) -> view::LayerData {
            const std::shared_ptr<const StationContent>& content =
                stations.data();
            return view::StationsData{
                .kind = content->kind,
                .table = core::Shared<core::StationTable>::of(content->table)
                             .value()};
          },
          [](const HwmLayer& marks) -> view::LayerData {
            const core::Shared<HwmData>& data = marks.data();
            // The content within the data, which it keeps.
            return core::Shared<view::HwmContent>::of(
                       {data.pointer(), &data->content})
                .value();
          }},
      layer.content);
}

/// Compare's range as it was asked for; before the first station has started,
/// the one that it will start with.
[[nodiscard]] core::QueryRange compared_range(const SessionParts& parts) {
  const CompareRange* const range = parts.compare.data().range();
  return range != nullptr ? asked_of(*range) : parts.query.request().range;
}

[[nodiscard]] std::optional<view::CompareWork> compare_of(
    const SessionParts& parts) {
  const CompareSet::Members& members = parts.compare.set().members();
  if (std::ranges::none_of(
          members, [](const auto& member) { return member.has_value(); })) {
    return std::nullopt;
  }
  view::CompareWork work{.range = compared_range(parts),
                         .measure = parts.compare.measure()};
  std::ranges::transform(
      members, work.members.begin(), [](const std::optional<Member>& member) {
        return member.transform([](const Member& m) {
          return view::ComparedWork{.choice = view::saved_choice(m.choice),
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

[[nodiscard]] view::SessionLook look_of(const SessionParts& parts) {
  const CompareSet& set = parts.compare.set();
  const CompareRange* const compared = parts.compare.data().range();
  return {.camera = parts.camera.position(),
          .range = parts.query.request().range,
          .selected = selected_of(parts),
          .window = window_of(*parts.details.chart()),
          .compared_at =
              compared != nullptr ? instants_of(*compared) : std::nullopt,
          .highlighted = set.highlighted().and_then(
              [&set](MemberId id) { return set.slot_of(id); }),
          .picked_datum = parts.query.picked_datum(),
          .comparing = parts.compare.panel().comparing()};
}

/// The network's answer that `ready` shows; null for a file's series.
[[nodiscard]] const FetchedArrival* answer_in(const Ready& ready) {
  return std::get_if<FetchedArrival>(&ready.arrival);
}

/// What is shown of the networks' answers.
[[nodiscard]] std::vector<const FetchedArrival*> arrivals_in(
    const SessionParts& parts) {
  std::vector<const FetchedArrival*> found;
  const auto keep = [&found](const FetchedArrival* arrival) {
    if (arrival != nullptr) {
      found.push_back(arrival);
    }
  };
  if (const auto* const ready = std::get_if<Ready>(&parts.details.state())) {
    keep(answer_in(*ready));
  }
  std::ranges::for_each(
      parts.compare.set().members(), [&](const std::optional<Member>& member) {
        const MemberState* const state =
            member ? parts.compare.data().state(member->id) : nullptr;
        const auto* const ready =
            state != nullptr ? std::get_if<Ready>(state) : nullptr;
        if (ready != nullptr) {
          keep(answer_in(*ready));
        }
      });
  keep(parts.comparison.gauge_arrival());
  return found;
}

/// Whether data that a session can have are still on their way to the screen.
[[nodiscard]] bool is_waiting(const SessionParts& parts) {
  const bool member_waits = std::ranges::any_of(
      parts.compare.set().members(), [&](const std::optional<Member>& member) {
        const MemberState* const state =
            member ? parts.compare.data().state(member->id) : nullptr;
        return member and (state == nullptr or
                           (not std::holds_alternative<Ready>(*state) and
                            not unanswered(*state)));
      });
  // The gauge beside a run is asked once the run is shown.
  const std::optional<view::StationRef> station = parts.selection.station();
  const bool gauge_waits =
      station and std::holds_alternative<view::ProjectStationRef>(*station) and
      parts.comparison.gauge_arrival() == nullptr;
  return member_waits or gauge_waits or
         std::holds_alternative<Loading>(parts.details.state());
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

WorkNow work_now(const SessionParts& parts, const view::TypeStates& types) {
  const PairChoices pairs = parts.pairs.choices();
  WorkNow now{
      .work = {.layers = core::to_vector(parts.layers.layers() |
                                         std::views::transform(work_of)),
               .types = view::with_shown(types, parts.networks.shown()),
               .pairing = {.tolerance = pairs.tolerance,
                           .manual = pairs.manual,
                           .against_tide = pairs.against_tide},
               .compare = compare_of(parts)},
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
                                view::SessionWork work) {
  return {.state = {.work = std::move(work),
                    .data = core::to_vector(parts.layers.layers() |
                                            std::views::transform(data_of)),
                    .look = look_of(parts),
                    .answers = {}},
          .shown = core::filter_map(arrivals_in(parts),
                                    [&parts](const FetchedArrival* arrival) {
                                      return with_place(parts, *arrival);
                                    }),
          .coming = is_waiting(parts) ? parts.answers.good()
                                      : std::vector<SharedAnswer>{}};
}

view::SessionState completed(CapturedSession captured) {
  std::vector<SharedAnswer> answers = core::filter_map(
      captured.shown,
      [](const ShownAnswer& shown) -> std::optional<SharedAnswer> {
        SharedAnswer answer =
            saved_answer(shown.arrival, shown.name, shown.location);
        return answer != nullptr ? std::optional{std::move(answer)}
                                 : std::nullopt;
      });
  std::ranges::move(captured.coming, std::back_inserter(answers));
  // One that Details and Compare both show is kept once. A loop: the first
  // of equals stays, and a session has few.
  for (SharedAnswer& answer : answers) {
    const bool there = std::ranges::any_of(
        captured.state.answers, [&answer](const SharedAnswer& kept) {
          return kept->asked() == answer->asked() and
                 kept->parts().range == answer->parts().range;
        });
    if (not there) {
      captured.state.answers.push_back(std::move(answer));
    }
  }
  return std::move(captured.state);
}

}  // namespace mov::app
