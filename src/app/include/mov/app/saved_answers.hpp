// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/view/saved_answer.hpp"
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
/// | Who            | Where                                              |
/// |----------------|----------------------------------------------------|
/// | SelectionFetch | its restart, and once a USGS site's series are here |
/// | CompareData    | a member's start, likewise                         |
///
/// An answer is in one of three standings, one for all answers to a question:
/// - **given**: find() has it.
/// - **aside**: a Refresh or a Retry asks the network the question instead.
///   put_back() makes it given again, when that brought nothing.
/// - **spent**: the network has answered. An older answer never takes the place
///   of a newer one, so it is not given any more. It still names its station.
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
  /// The same over the instants `at`: for the compared stations, whose data are
  /// all of the same ones.
  [[nodiscard]] SharedAnswer find(const view::Question& asked,
                                  const core::TimeRange& at) const;

  /// The network is asked instead: the answers given to `asked` are set aside.
  void set_aside(const view::Question& asked);
  /// Gives again what was set aside; whether anything was.
  bool put_back(const view::Question& asked);
  /// Whether put_back() has something to give.
  [[nodiscard]] bool is_aside(const view::Question& asked) const;
  /// The network has answered `asked`: no saved answer to it is given again.
  void spend(const view::Question& asked);

  /// `station` as saved, whatever the standing of its answer; nullopt when the
  /// session has none of it.
  [[nodiscard]] std::optional<Place> place_of(
      const view::StationRef& station) const;

 Q_SIGNALS:
  /// The answers are another session's.
  void replaced();

 private:
  enum class Standing : std::uint8_t { given, aside, spent };
  struct Entry {
    SharedAnswer answer;
    Standing standing = Standing::given;
  };

  /// Gives every answer to `asked` that is in `from` the standing `to`; whether
  /// there was one.
  bool move_all(const view::Question& asked, Standing from, Standing to);

  std::vector<Entry> entries_;
};

}  // namespace mov::app
