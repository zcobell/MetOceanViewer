// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "mov/app/request_budget.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/session.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// A saved answer, shared read-only. Never null where one is held; the
/// functions that look one up return null for none.
using SharedAnswer = std::shared_ptr<const view::SavedAnswer>;

/// The open session's answers (docs/phase6-design.md §5): a restore fills the
/// table, and New and Open replace it.
///
/// Whoever is about to fetch asks here first (find), and with an answer it
/// sends nothing:
///
/// | Who            | Where                                                  |
/// |----------------|--------------------------------------------------------|
/// | SelectionFetch | its restart                                            |
/// | CompareData    | a member's start, and once its USGS site's series come |
///
/// **An older answer never takes the place of a newer one.** Whoever gets newer
/// data says so (newer_came), and from then on:
/// - no answer to that question over the same instants is given to anyone;
/// - one over other instants, as of "the latest 3 days" of the day of saving,
///   is given only to who names those instants: the compared stations, which
///   are all shown over the same ones.
///
/// **To pass the table by is the asker's own affair**: one that a Refresh or a
/// Retry sends to the network does not call find(), and when that brings
/// nothing it calls find() again. Nothing is set aside here, so no asker takes
/// or gives back another's answer.
///
/// **What a file asks and has no answer to** is asked of the networks as far as
/// one RequestBudget goes (budget_for), until the user asks for it (lift).
///
/// Whatever became of its answer, a station keeps its name, place, choice and
/// USGS series here.
///
/// Asking takes time in the number of answers: a session has one for each
/// station that was shown, not one for each station of a catalog.
///
/// GUI thread.
class SavedAnswers : public QObject {
  Q_OBJECT

 public:
  /// A station's name and place as saved.
  struct Place {
    core::StationText name;
    core::Location location;
    friend bool operator==(const Place&, const Place&) = default;
  };

  /// What a session file asks: data of a station over a range, or, without
  /// one, of the gauge beside a run's station.
  struct AskedByFile {
    view::StationRef station;
    std::optional<core::QueryRange> range;
    friend bool operator==(const AskedByFile&, const AskedByFile&) = default;
  };

  explicit SavedAnswers(QObject* parent = nullptr);
  SavedAnswers(const SavedAnswers&) = delete;
  SavedAnswers& operator=(const SavedAnswers&) = delete;
  SavedAnswers(SavedAnswers&&) = delete;
  SavedAnswers& operator=(SavedAnswers&&) = delete;
  ~SavedAnswers() override;

  /// Holds `answers`, none of them null, in place of all others; none for a new
  /// session. Emits `replaced`.
  void replace(std::vector<SharedAnswer> answers);

  /// The answer given to `asked`; null for none. Of several, over other
  /// instants, the first of replace()'s.
  [[nodiscard]] SharedAnswer find(const view::Question& asked) const;
  /// The same over the instants `at`: for the compared stations.
  [[nodiscard]] SharedAnswer find(const view::Question& asked,
                                  const core::TimeRange& at) const;

  /// The answers that can still be given to someone, in replace()'s order.
  [[nodiscard]] std::vector<view::KeptAnswer> good() const;

  /// `questions` were asked by a session file and not by the user, who has
  /// not seen yet what they take: call it once a session is in place.
  void limit(std::vector<AskedByFile> questions);
  /// The user has asked for the data of `station`.
  void lift(const view::StationRef& station);
  /// What may be sent for a question; null for no limit, as of what the user
  /// asks. All that a file asks shares one budget. Good until replace().
  [[nodiscard]] RequestBudget* budget_for(const view::Question& asked);
  /// The same for the gauge beside the station `run`.
  [[nodiscard]] RequestBudget* budget_for(const view::ProjectStationRef& run);

  /// Newer data than any saved ones have come to answer `asked`, over the
  /// instants `at` (the class comment).
  void newer_came(const view::Question& asked, const core::TimeRange& at);

  /// `station` as saved; nullopt when the session has no answer of it.
  [[nodiscard]] std::optional<Place> place_of(
      const view::StationRef& station) const;
  /// What was picked of `station`, over `range` where the session has that;
  /// nullopt when it has no answer of the station.
  [[nodiscard]] std::optional<view::SavedChoice> choice_of(
      const view::StationRef& station, const core::QueryRange& range) const;
  /// The series that `choice` (a StationChoice or a MemberChoice) waits for,
  /// when it is of a USGS site that the session has them of; else null. Good
  /// until replace().
  template <class Choice>
  [[nodiscard]] const view::UsgsAnswer* series_for(const Choice& choice) const {
    const auto* const usgs = std::get_if<view::UsgsChoice>(&choice);
    return usgs != nullptr and
                   std::holds_alternative<view::UsgsPending>(usgs->series)
               ? site_of(usgs->station)
               : nullptr;
  }

 Q_SIGNALS:
  /// The answers are another session's.
  void replaced();

 private:
  [[nodiscard]] const view::UsgsAnswer* site_of(
      const core::StationId<core::provider::Usgs>& station) const;

  /// What newer data have come since, in rising order: the higher stays.
  enum class Newer : std::uint8_t { none, other_instants, same_instants };
  struct Entry {
    SharedAnswer answer;
    Newer newer = Newer::none;
  };

  [[nodiscard]] RequestBudget* budget_of(const AskedByFile& question);

  std::vector<Entry> entries_;
  std::vector<AskedByFile> by_file_;
  RequestBudget budget_;
};

}  // namespace mov::app
