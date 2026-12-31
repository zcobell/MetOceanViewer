// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/session_install.hpp"

#include <QString>
#include <QtCore/QtTypes>
#include <algorithm>
#include <cstddef>
#include <expected>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/compare.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/plain_line.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/session.hpp"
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
                                 const view::StationSettings& set,
                                 const view::StationsData& data) {
  // The reader has refused settings that do not fit the file's columns.
  return StationLayer::make(value_or_throw(build_station_content(
                                id, data.kind, data.table.pointer())),
                            set.role, set.color, set.line, set.series.fields())
      .value();
}

[[nodiscard]] Content content_of(view::LayerId id,
                                 const view::MarksSettings& set,
                                 const core::Shared<view::HwmContent>& data) {
  HwmLayer layer = value_or_throw(HwmLayer::make(id, *data, set.classes));
  layer.set_plot_settings(set.plot);
  return layer;
}

/// Room for any name that is worth reading.
constexpr qsizetype longest_name = 255;

/// The layer's name on one line. A file that anybody can have written may have
/// none that can be seen, or one of any length.
[[nodiscard]] QString name_of(const view::LayerWork& work) {
  QString name = plain_line(work.name);
  if (name.isEmpty()) {
    name = plain_line(work.source);
  }
  if (name.isEmpty()) {
    return QStringLiteral("Layer");
  }
  if (name.size() > longest_name) {
    const bool splits_pair = name.at(longest_name - 1).isHighSurrogate();
    name.truncate(splits_pair ? longest_name - 1 : longest_name);
  }
  return name;
}

[[nodiscard]] ProjectLayer layer_of(const view::LayerWork& work,
                                    const view::LayerData& data) {
  return {.id = work.id,
          .name = name_of(work),
          .source = work.source,
          .shown = work.shown,
          .content = std::visit(
              core::Overloaded{
                  [&](const view::StationSettings& set,
                      const view::StationsData& stations) {
                    return content_of(work.id, set, stations);
                  },
                  [&](const view::MarksSettings& set,
                      const core::Shared<view::HwmContent>& marks) {
                    return content_of(work.id, set, marks);
                  },
                  [](const auto&, const auto&) -> Content {
                    throw std::logic_error{"data of another kind of layer"};
                  }},
              work.settings, data)};
}

[[nodiscard]] RestoredCompare restored(const view::CompareWork& work,
                                       const view::SessionLook& look) {
  RestoredCompare compare{.members = {},
                          .range = work.range,
                          .at = look.compared_at,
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
                                parts.query.start_with(std::move(made));
                                parts.selection.restore(station);
                              },
                              [&parts](const view::HwmRef& mark) {
                                parts.selection.restore(mark);
                              }},
             selected);
}

}  // namespace

std::expected<PreparedSession, io::Cancelled> prepare_session(
    view::SessionState state, const core::StopToken& stop) {
  std::vector<ProjectLayer> layers;
  layers.reserve(state.work.layers.size());
  // A loop: it ends at a stop.
  for (std::size_t i = 0; i < state.work.layers.size(); ++i) {
    if (stop.stop_requested()) {
      return std::unexpected{io::Cancelled{}};
    }
    layers.push_back(layer_of(state.work.layers[i], state.data.at(i)));
  }
  return PreparedSession{.layers = PreparedLayers{std::move(layers)},
                         .work = std::move(state.work),
                         .look = std::move(state.look),
                         .answers = std::move(state.answers)};
}

void install_session(const SessionParts& parts, PreparedSession next) {
  parts.selection.clear();
  parts.compare.panel().setComparing(false);
  parts.compare.forget();

  drop_on_pool(parts.layers.replace(std::move(next.layers)));
  parts.networks.set_shown(
      view::saved_types(next.work.types, view::default_shown_types));
  parts.pairs.replace_choices(
      {.tolerance = next.work.pairing.tolerance,
       .manual = std::move(next.work.pairing.manual),
       .against_tide = std::move(next.work.pairing.against_tide)});
  parts.answers.replace(std::move(next.answers));

  parts.query.restore(next.look.range, next.look.picked_datum);
  if (next.look.selected) {
    select(parts, *next.look.selected);
  }
  if (next.work.compare) {
    parts.compare.restore(restored(*next.work.compare, next.look));
    parts.compare.panel().setComparing(next.look.comparing);
  }
  parts.camera.go_to(next.look.camera);
}

}  // namespace mov::app
