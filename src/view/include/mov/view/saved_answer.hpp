// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <variant>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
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
/// same question next year, though another request (edited_request). Two are
/// equal when their ranges are and their choices ask the same (same_choice), so
/// equal questions need not have equal members.
struct Question {
  /// As it was asked for.
  core::QueryRange range;
  SavedChoice choice;
  friend bool operator==(const Question& a, const Question& b) {
    return a.range == b.range and same_choice(a.choice, b.choice);
  }
};

/// The question that `request` asks; nullopt when nothing is selected.
[[nodiscard]] std::optional<Question> question_of(const RequestState& request);

/// The choice behind a CO-OPS station's data: a SavedCoops that picks.
struct CoopsAnswer {
  core::StationId<core::provider::Coops> station;
  CoopsWish wish;
  friend bool operator==(const CoopsAnswer&, const CoopsAnswer&) = default;
};
/// The choice behind a USGS site's data, with all of the site's series, for its
/// menu.
struct UsgsAnswer {
  core::StationId<core::provider::Usgs> station;
  core::usgs::ByParameter series;
  core::usgs::SiteSeries site;
  friend bool operator==(const UsgsAnswer&, const UsgsAnswer&) = default;
};
/// What a network was asked when it answered: one alternative per network. A
/// project station is none, as nobody asks for its data.
using AnsweredChoice = std::variant<CoopsAnswer, UsgsAnswer, NdbcChoice>;

/// `answered` without a site's series.
[[nodiscard]] SavedChoice saved_choice(const AnsweredChoice& answered);

/// `station` as its answer keeps it; nullopt for a choice that no network can
/// have answered: nothing or a project station selected, nothing picked of a
/// CO-OPS station, or a USGS site whose series are not known or not chosen.
[[nodiscard]] std::optional<AnsweredChoice> answered_choice(
    const StationChoice& station);

/// What a SavedAnswer is made of.
struct SavedAnswerParts {
  /// As it was asked for.
  core::QueryRange range;
  AnsweredChoice choice;
  /// The instants that `range` was when it was fetched.
  core::TimeRange at;
  /// When the series arrived from the network.
  core::Time fetched;
  /// The station's name and place, for when no catalog has it.
  core::StationText name;
  core::Location location;
  /// The series; of NDBC every column of the file, whichever is shown.
  std::vector<SeriesInput> inputs;
  friend bool operator==(const SavedAnswerParts&,
                         const SavedAnswerParts&) = default;
};

/// Why SavedAnswer::make made none.
enum class SavedAnswerError : std::uint8_t {
  /// `at` is no instants of `range`: another range than a Between, or not as
  /// long as a Latest.
  other_instants,
};

/// A station's data as a session keeps them. Its instants are its range's: only
/// make builds one.
class SavedAnswer {
 public:
  [[nodiscard]] static std::expected<SavedAnswer, SavedAnswerError> make(
      SavedAnswerParts parts);

  [[nodiscard]] const SavedAnswerParts& parts() const& noexcept {
    return parts_;
  }
  [[nodiscard]] const SavedAnswerParts& parts() const&& = delete;
  /// The question that it answers: its range, and what was picked.
  [[nodiscard]] const Question& asked() const& noexcept { return asked_; }
  [[nodiscard]] const Question& asked() const&& = delete;

  friend bool operator==(const SavedAnswer& a, const SavedAnswer& b) {
    return a.parts_ == b.parts_;  // asked_ is made of them
  }

 private:
  explicit SavedAnswer(SavedAnswerParts parts);

  SavedAnswerParts parts_;
  Question asked_;
};

/// `saved` chosen again, as a station that a session has is shown: with the
/// menus of `coops`, the CO-OPS catalog in use, or null before one is
/// installed; and what that no longer offers. `picked`, the datum that the user
/// picked since the session was opened, goes before the saved one where the
/// station serves it.
[[nodiscard]] Relisted<MemberChoice> choose_again(
    const SavedChoice& saved, const io::CoopsCatalog* coops,
    const std::optional<core::coops::Datum>& picked);

}  // namespace mov::view
