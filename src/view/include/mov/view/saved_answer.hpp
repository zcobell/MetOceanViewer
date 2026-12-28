// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <variant>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"

/// What a session keeps of a station's data, and the question that they answer
/// (docs/phase6-design.md section 5). While the session is open, whoever asks
/// that question gets this answer, and nothing is sent.
namespace mov::view {

/// A CO-OPS station and what is picked of it; no pick for a station that never
/// had menus to pick from.
struct SavedCoops {
  core::StationId<core::provider::Coops> station;
  std::optional<CoopsWish> wish;
  friend bool operator==(const SavedCoops&, const SavedCoops&) = default;
};

/// A USGS site and its series; none while the site's series are not known, and
/// for a site without a series to ask.
struct SavedUsgs {
  core::StationId<core::provider::Usgs> station;
  std::optional<core::usgs::ByParameter> series;
  friend bool operator==(const SavedUsgs&, const SavedUsgs&) = default;
};

/// A MemberChoice without its menus, which come from a catalog or a server: a
/// session stores it, and compares it with what is asked now. One alternative
/// per network, and a project station.
using SavedChoice =
    std::variant<SavedCoops, SavedUsgs, NdbcChoice, ProjectStation>;

/// What `choice` picks: of a choice with menus the rows chosen, of one without
/// them its wish. So to save before a catalog or a site's series are here
/// loses nothing.
[[nodiscard]] SavedChoice saved_choice(const MemberChoice& choice);

/// `saved` as a choice whose menus are not known: relist_member and
/// adopt_member give it them.
[[nodiscard]] MemberChoice from_saved(const SavedChoice& saved);

/// Whether both ask the same of the same station. What changes no request does
/// not count: the NDBC column shown, who chose a datum, and the datum of a
/// product that takes none.
[[nodiscard]] bool same_choice(const SavedChoice& a, const SavedChoice& b);

/// What is asked of a station, whatever the time is: "the latest 7 days" is the
/// same question next year, though another request (edited_request).
struct Question {
  /// As it was asked for.
  core::QueryRange range;
  SavedChoice choice;
  friend bool operator==(const Question&, const Question&) = default;
};

/// The question that `request` asks; nullopt when nothing is selected.
[[nodiscard]] std::optional<Question> question_of(const RequestState& request);

/// Whether the ranges asked for are equal and the choices the same
/// (same_choice).
[[nodiscard]] bool same_question(const Question& a, const Question& b);

/// A station's data as a session keeps them.
struct SavedAnswer {
  Question asked;
  /// The instants that `asked`'s range was when it was fetched.
  core::TimeRange at;
  /// When the series arrived from the network.
  core::Time fetched;
  /// The station's name and place, for when no catalog has it.
  core::StationText name;
  core::Location location;
  /// A USGS site's series, for its menu; nullopt for the other networks.
  std::optional<core::usgs::SiteSeries> site;
  /// The series; of NDBC every column of the file, whichever is shown.
  std::vector<SeriesInput> inputs;
};

}  // namespace mov::view
