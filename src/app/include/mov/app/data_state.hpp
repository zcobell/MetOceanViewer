// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QtCore/QtTypes>
#include <memory>
#include <optional>
#include <type_traits>
#include <variant>

#include "mov/app/displayed.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"

/// The states of a station's data that Details (DetailsState, details.hpp) and
/// the compared stations (MemberState, compare_data.hpp) share: on their way,
/// or here and displayed. The others are what a fetch ends in without data
/// (station_fetch.hpp).
namespace mov::app {

class ProjectLayerListModel;

/// A fetch under way.
struct Loading {
  FetchProgress progress;
  friend constexpr bool operator==(const Loading&, const Loading&) = default;
};

/// What a fetch that got no data ended in.
using Unanswered =
    std::variant<Unlisted, NotOffered, Failed, Stalled, Cancelled, HeldBack>;

/// What a fetch for newer data than those shown ended in, which are shown
/// still. Of a Cancel the user knows, and what was held back was no refresh.
using WhyNotRefreshed = std::variant<Unlisted, NotOffered, Failed, Stalled>;

/// `ended` as that; nullopt for any other state.
template <class... States>
[[nodiscard]] std::optional<WhyNotRefreshed> why_not_refreshed(
    const std::variant<States...>& ended) {
  return std::visit(
      []<class S>(const S& state) -> std::optional<WhyNotRefreshed> {
        if constexpr (std::is_constructible_v<WhyNotRefreshed, const S&>) {
          return state;
        } else {
          return std::nullopt;
        }
      },
      ended);
}

/// What a network answered, now or before the session was saved: the series, of
/// which station, for which request, and when.
struct FetchedArrival {
  AnswerSource raw;
  view::StationRef station;
  /// The range as it was asked for: "the latest 7 days" also of a compared
  /// station, whose `request` has the instants of its set.
  core::QueryRange asked;
  /// The request state at the outcome. Compare fetches with
  /// view::edited_request, which ignores the NDBC column.
  view::RequestState request;
  /// The instants `request`'s range was when it was sent; of a saved answer
  /// those that it was saved with, whatever a Latest range is now.
  core::TimeRange requested;
  /// When the series arrived from the network.
  core::Time fetched;
};

/// `answer` as it is given for `request`, which asks its question of `station`.
[[nodiscard]] FetchedArrival saved_arrival(
    std::shared_ptr<const view::SavedAnswer> answer, view::StationRef station,
    view::RequestState request);
/// The saved answer that `arrival` is; null for what was fetched since the
/// session was opened.
[[nodiscard]] std::shared_ptr<const view::SavedAnswer> saved_in(
    const FetchedArrival& arrival);

/// `arrival` as a session keeps it, of the station called `name` at `location`:
/// the answer to the question that the arrival itself was asked. One that is a
/// saved answer already is shared; of others the series are copied, being
/// values. Null for an arrival that answers no question, which a fetch never
/// makes.
[[nodiscard]] std::shared_ptr<const view::SavedAnswer> saved_answer(
    const FetchedArrival& arrival, core::StationText name,
    core::Location location);

/// A project station's series: its file's, all of them. Nobody asked a server
/// for them, over no range, and they never go out of date.
struct ProjectArrival {
  ProjectSeries raw;
  view::ProjectStationRef station;
};

/// Whether `project` is of a run, whose gauge is looked for.
[[nodiscard]] inline bool is_of_run(const ProjectArrival& project) {
  return project.raw.role == view::LayerRole::model;
}

/// Series as they arrived. Every display of them, in whatever units and zone,
/// starts from this.
using Arrival = std::variant<FetchedArrival, ProjectArrival>;

/// The series of `station` as its layer is now, settings and all; nullopt when
/// `layers` has no such layer of stations (any more).
[[nodiscard]] std::optional<ProjectSeries> series_of(
    const ProjectLayerListModel& layers,
    const view::ProjectStationRef& station);
/// `arrival` with the settings that a project station's layer has now; as it
/// is for a fetched station, and for one whose layer is gone. Every display is
/// made of this, and is out of date once its source is not this one's.
[[nodiscard]] Arrival up_to_date(Arrival arrival,
                                 const ProjectLayerListModel& layers);
/// Whether `arrival` is of a station of `layer`.
[[nodiscard]] bool is_of(const Arrival& arrival, view::LayerId layer);

/// What a display of `arrival` derives its series from.
[[nodiscard]] SeriesSource source_of(const Arrival& arrival);
/// The derivation of what a gauge answered, with the column that was asked of a
/// buoy, and of a project station's series as its layer is now: nullopt where
/// series_of has none. Every comparison of a run with a gauge is made of these.
[[nodiscard]] Derivation derivation_of(const FetchedArrival& arrival,
                                       core::UnitSystem units);
[[nodiscard]] std::optional<Derivation> derivation_of(
    const ProjectLayerListModel& layers, const view::ProjectStationRef& station,
    core::UnitSystem units);
/// The station that `arrival`'s series are of.
[[nodiscard]] view::StationRef station_of(const Arrival& arrival);
/// The instants asked for; nullopt for a project station.
[[nodiscard]] std::optional<core::TimeRange> requested_of(
    const Arrival& arrival);

/// An arrival, displayed: `shown` is in the display `inputs`.
struct Ready {
  std::shared_ptr<const Displayed> shown;
  Arrival arrival;
  DisplayInputs inputs;
};

/// How much a message about a station's data is made of, in Details and in the
/// row of a compared station (severity_of). QML names the levels
/// `Severity.Failure` and so on.
class Severity {
  Q_GADGET

 public:
  enum class Level : quint8 {
    Info,     ///< nothing went wrong: a Cancel, a station that is not listed
    Warning,  ///< the provider went silent
    Failure,  ///< the fetch failed
  };
  Q_ENUM(Level)
};

/// The one rule of what is a failure, for Details and the compared stations.
template <class... States>
[[nodiscard]] Severity::Level severity_of(
    const std::variant<States...>& state) {
  if (std::holds_alternative<Failed>(state)) {
    return Severity::Level::Failure;
  }
  return std::holds_alternative<Stalled>(state) ? Severity::Level::Warning
                                                : Severity::Level::Info;
}

}  // namespace mov::app
