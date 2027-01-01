// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/session_install.hpp"

#include <QString>
#include <algorithm>
#include <expected>
#include <new>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/add_data.hpp"
#include "mov/app/compare.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/layer_name.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/session.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/type_visibility.hpp"

namespace mov::app {

namespace {

/// The value of `made`, or its throw again: the task's guard catches it.
template <class T>
[[nodiscard]] T value_or_throw(std::expected<T, fetch::Thrown> made) {
  if (made) {
    return *std::move(made);
  }
  if (made.error() == fetch::Thrown::out_of_memory) {
    throw std::bad_alloc{};
  }
  throw std::runtime_error{"a session's layer could not be built"};
}

using Content = std::variant<StationLayer, HwmLayer>;

[[nodiscard]] Content content_of(view::LayerId id,
                                 const view::StationsLayer& stations) {
  const auto& [set, data] = stations;
  // The reader has refused settings that do not fit the file's columns.
  return StationLayer::make(value_or_throw(build_station_content(
                                id, data.kind, data.table.pointer())),
                            set.role, set.color, set.line, set.series.fields())
      .value();
}

[[nodiscard]] Content content_of(view::LayerId id,
                                 const view::MarksLayer& marks) {
  const auto& [set, data] = marks;
  HwmLayer layer = value_or_throw(HwmLayer::make(id, *data, set.classes));
  layer.set_plot_settings(set.plot);
  return layer;
}

/// The layer's name. A file that anybody can have written may have none that
/// can be seen.
[[nodiscard]] QString name_of(const view::LayerState& layer) {
  const QString name = layer_name(layer.name);
  const QString named = name.isEmpty() ? layer_name(layer.source) : name;
  return named.isEmpty() ? QStringLiteral("Layer") : named;
}

[[nodiscard]] ProjectLayer layer_of(const view::LayerState& layer) {
  const auto& [id, name, source, shown, content] = layer;
  return {
      .id = id,
      .name = name_of(layer),
      .source = source,
      .shown = shown,
      .content = std::visit(
          [its = id](const auto& of) { return content_of(its, of); }, content)};
}

[[nodiscard]] RestoredCompare restored(const view::CompareWork& work,
                                       const view::CompareLook& look) {
  RestoredCompare compare{.members = {},
                          .range = work.range,
                          .at = look.at,
                          .measure = work.measure,
                          .highlighted = look.highlighted};
  std::ranges::transform(
      work.members, compare.members.begin(),
      [](const std::optional<view::ComparedWork>& member) {
        return member.transform([](const view::ComparedWork& m) {
          return KeptMember{.choice = view::from_saved(m.choice),
                            .shown = m.shown};
        });
      });
  return compare;
}

void select(const SessionParts& parts,
            const std::variant<view::SavedChoice, view::HwmRef>& selected) {
  std::visit(core::Overloaded{[&parts](const view::SavedChoice& choice) {
                                view::MemberChoice made =
                                    view::from_saved(choice);
                                const view::StationRef station =
                                    view::station_of(made);
                                // First: to select asks for the choice that
                                // the query has.
                                parts.query.start_with(std::move(made));
                                parts.selection.restore(station);
                              },
                              [&parts](const view::HwmRef& mark) {
                                parts.selection.restore(mark);
                              }},
             selected);
}

/// What the session in `parts` asks of the networks, of the stations that it
/// shows: the selected one's data or those of the gauge beside it, and the
/// compared ones'.
[[nodiscard]] std::vector<SavedAnswers::AskedByFile> asked_by_file(
    const SessionParts& parts,
    const std::optional<view::CompareWork>& compare) {
  using Asked = SavedAnswers::AskedByFile;
  const auto asked = [](const view::StationRef& station,
                        const core::QueryRange& range) {
    const bool of_file =
        std::holds_alternative<view::ProjectStationRef>(station);
    return Asked{.station = station,
                 .range = of_file ? std::nullopt : std::optional{range}};
  };
  std::vector<Asked> all;
  if (compare) {
    all = core::filter_map(parts.compare.set().members(),
                           [&](const std::optional<Member>& member) {
                             return member.transform([&](const Member& m) {
                               return asked(view::station_of(m.choice),
                                            compare->range);
                             });
                           });
  }
  if (const auto selected = parts.selection.station()) {
    all.push_back(asked(*selected, parts.query.request().range));
  }
  return all;
}

}  // namespace

std::expected<PreparedSession, io::Cancelled> prepare_session(
    view::SessionState state, const core::StopToken& stop) {
  auto& [layers, types, pairing, compare, look, answers] = state;
  std::vector<ProjectLayer> built;
  built.reserve(layers.size());
  std::vector<LayerShare> shares;
  shares.reserve(layers.size());
  // A loop: it ends at a stop.
  for (const view::LayerState& layer : layers) {
    if (stop.stop_requested()) {
      return std::unexpected{io::Cancelled{}};
    }
    built.push_back(layer_of(layer));
    shares.push_back({.id = layer.id, .share = view::share_of(layer)});
  }
  return PreparedSession{
      .layers = PreparedLayers{std::move(built)},
      .shares = std::move(shares),
      .types = std::move(types),
      .pairs = {.tolerance = pairing.tolerance,
                .manual = std::move(pairing.manual),
                .against_tide = std::move(pairing.against_tide)},
      .compare = std::move(compare),
      .look = std::move(look),
      .answers = core::to_vector(
          answers | std::views::transform(&view::KeptAnswer::pointer))};
}

// Without memory for the little that is left it ends the program, and is to.
// NOLINTNEXTLINE(bugprone-exception-escape)
void install_session(const SessionParts& parts, PreparedSession next) noexcept {
  // Each step stands where it does for a reason.
  // A file that is added from here on would go into the next session.
  parts.files.cancel_all(
      QStringLiteral("Not added: the session was closed first."));
  // While the old layers are still there to be let go of: what shows one of
  // their stations would look for it in the new ones.
  parts.selection.clear();
  parts.compare.panel().setComparing(false);
  parts.compare.forget();

  // Before whatever names a layer or its station.
  drop_on_pool(parts.layers.replace(std::move(next.layers)));
  parts.networks.set_shown(
      view::saved_types(next.types, view::default_shown_types));
  parts.pairs.replace_choices(std::move(next.pairs));
  // Before anything is selected or compared, which would ask a network for it.
  parts.answers.replace(std::move(next.answers));

  // Before the compared stations: both their choices and their range start from
  // the query's.
  parts.query.restore(next.look.range, next.look.picked_datum);
  if (next.look.selected) {
    select(parts, *next.look.selected);
  }
  if (next.compare) {
    const view::CompareLook look =
        next.look.compare.value_or(view::CompareLook{});
    parts.compare.restore(restored(*next.compare, look));
    // Last, so that the tray opens with its stations in it.
    parts.compare.panel().setComparing(look.comparing);
  }
  // Before the first of them is sent, which is on the next turn.
  parts.answers.limit(asked_by_file(parts, next.compare));
  parts.camera.go_to(next.look.camera);
}

}  // namespace mov::app
