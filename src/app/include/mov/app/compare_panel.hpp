// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <optional>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// The selected station while the panel is in Compare mode and add() would
/// take it, but for a full set: the row that offers to add it.
struct Candidate {
  view::StationRef station;
  /// The slot it would take; nullopt when the set is full.
  std::optional<view::CompareSlot> slot;
  friend bool operator==(const Candidate&, const Candidate&) = default;
};

/// The Details card in Compare mode (docs/chart-design.md §7.3): a row per
/// member of the CompareSet, whether the card shows them (Compare mode) or
/// the selected station, and the candidate row. It owns the mode and nothing
/// of the set's: a member and whether it is shown are the set's, asked when a
/// row is read, as SeriesListModel asks its Chart. What a fetch or a display
/// adds to a row joins as another object it reads.
///
/// Rows are in slot order. A row is not a slot: with A and C taken, C's row
/// is 1. QML names members by row, checked here; a row that is not there
/// changes nothing.
///
/// - When a layer goes, all its members have left the set before the first
///   of their rows goes. Until its turn comes, such a row still has its
///   letter and color, and no `shown`.
/// - candidateChanged means that candidate() may have changed. It comes only
///   in Compare mode, or as it ends.
/// - The rows follow the set's own signals, so a listener of them adds and
///   removes no member either (CompareSet).
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `ComparePanel`. Not final: QML's registration derives from it.
class ComparePanel : public QAbstractListModel {
  Q_OBJECT
  /// The number of rows, and the most there can be ("3 of 6 stations").
  Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)
  Q_PROPERTY(int capacity READ capacity CONSTANT FINAL)
  /// Compare mode: the Details card shows the set, not the selected station.
  Q_PROPERTY(bool comparing READ comparing WRITE setComparing NOTIFY
                 comparingChanged FINAL)
  /// The candidate row: whether there is one, its station's name, and the
  /// letter it would take, empty when the set is full (Add is off).
  Q_PROPERTY(bool hasCandidate READ hasCandidate NOTIFY candidateChanged FINAL)
  Q_PROPERTY(
      QString candidateName READ candidateName NOTIFY candidateChanged FINAL)
  Q_PROPERTY(QString candidateLetter READ candidateLetter NOTIFY
                 candidateChanged FINAL)

 public:
  enum Role : int {
    /// The member's color, an index into Tokens.compareSlots; QML's role
    /// name is `swatch`, as a series' is.
    ColorRole = Qt::UserRole + 1,
    /// "A" to "F".
    LetterRole,
    /// The station's name; its id when it has none.
    NameRole,
    /// Where it comes from: "NOAA CO-OPS", or a project layer's file.
    SourceNameRole,
    /// Member::shown.
    ShownRole,
  };
  Q_ENUM(Role)

  /// Each reference must outlive the object.
  ComparePanel(CompareSet& set, const Selection& selection,
               StationSources sources, QObject* parent = nullptr);
  ComparePanel(const ComparePanel&) = delete;
  ComparePanel& operator=(const ComparePanel&) = delete;
  ComparePanel(ComparePanel&&) = delete;
  ComparePanel& operator=(ComparePanel&&) = delete;
  ~ComparePanel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
  [[nodiscard]] int count() const noexcept {
    return static_cast<int>(rows_.size());
  }
  [[nodiscard]] static constexpr int capacity() noexcept {
    return static_cast<int>(view::CompareSlot::count);
  }

  Q_INVOKABLE void remove(int row);
  Q_INVOKABLE void setShown(int row, bool shown);

  [[nodiscard]] bool comparing() const noexcept { return comparing_; }
  /// Changes neither the set nor the selection.
  void setComparing(bool comparing);
  /// Worked out when asked, so it is never behind the selection or the set.
  [[nodiscard]] std::optional<Candidate> candidate() const;
  [[nodiscard]] bool hasCandidate() const;
  [[nodiscard]] QString candidateName() const;
  [[nodiscard]] QString candidateLetter() const;
  /// CompareSet::add of the candidate's station; nothing without one.
  Q_INVOKABLE void addCandidate();

 Q_SIGNALS:
  void countChanged();
  void comparingChanged();
  void candidateChanged();

 private:
  /// Who a row is, which never changes while the member stays. The row's own
  /// copy, since a model still answers for a row that is about to go, and the
  /// member has left the set by then.
  struct Row {
    MemberId id;
    view::CompareSlot slot;
    view::StationRef station;
  };

  void on_added(const Member& member, view::CompareSlot slot);
  void on_removed(const Member& member);
  void on_shown_changed(MemberId id);
  /// Every name is read again: a catalog may name a station.
  void on_catalog_installed();
  /// candidateChanged in Compare mode; outside it there is none to change.
  void tell_candidate();
  /// The row at `row`; null when it is not there.
  [[nodiscard]] const Row* at(int row) const noexcept;

  CompareSet* set_;
  const Selection* selection_;
  StationSources sources_;
  std::vector<Row> rows_;
  bool comparing_ = false;
};

}  // namespace mov::app
