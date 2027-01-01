// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstddef>
#include <optional>

#include "mov/app/compare_set.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::app {

class CompareData;

/// A comparison that was cleared, as it can be put back: its stations in their
/// slots, and its range. It has at least one station, so that "nothing to put
/// back" is the lack of one.
class ClearedCompare {
 public:
  /// Of the stations `taken` out, compared over `asked`; nullopt without one.
  [[nodiscard]] static std::optional<ClearedCompare> make(
      KeptMembers taken, std::optional<core::QueryRange> asked);

  [[nodiscard]] const KeptMembers& members() const noexcept { return members_; }
  /// The range as it was asked for ("the last 3 days", not their instants);
  /// nullopt when the comparison had none yet (CompareData::range).
  [[nodiscard]] const std::optional<core::QueryRange>& asked() const noexcept {
    return asked_;
  }
  /// How many stations there were, and how many of them can still come back.
  [[nodiscard]] std::size_t taken_out() const noexcept { return taken_out_; }
  [[nodiscard]] std::size_t left() const noexcept;

  /// Without the stations of project layer `layer`; nullopt when no other is
  /// left.
  [[nodiscard]] std::optional<ClearedCompare> without(
      view::LayerId layer) const;
  /// With the choices as a member's become under a newly installed `catalog`
  /// (view::relist_member).
  [[nodiscard]] ClearedCompare relisted(const io::CoopsCatalog& catalog) const;

  friend bool operator==(const ClearedCompare&,
                         const ClearedCompare&) = default;

 private:
  ClearedCompare(KeptMembers members, std::optional<core::QueryRange> asked,
                 std::size_t taken_out);

  KeptMembers members_;
  std::optional<core::QueryRange> asked_;
  std::size_t taken_out_;
};

/// Clears the comparison at once, and offers to undo it (docs/chart-design.md
/// §6.3, decision 152).
///
/// The offer stands while the set stays empty: the first station added, by any
/// way, ends it. Meanwhile it follows what a member would: a new catalog lists
/// its choices again, and the stations of a removed project layer leave it.
///
/// An Undo brings back the stations, their choices, their lines shown or
/// hidden, and the range. Their data are fetched again. It does not bring back
/// the highlight, the chart's window or a Cancel.
///
/// GUI thread.
class CompareUndo : public QObject {
  Q_OBJECT

 public:
  /// Each reference must outlive the object.
  CompareUndo(CompareSet& set, CompareData& data, StationSources stations,
              QObject* parent = nullptr);
  CompareUndo(const CompareUndo&) = delete;
  CompareUndo& operator=(const CompareUndo&) = delete;
  CompareUndo(CompareUndo&&) = delete;
  CompareUndo& operator=(CompareUndo&&) = delete;
  ~CompareUndo() override;

  /// What undo() would bring back; nullopt when there is nothing to undo.
  [[nodiscard]] const std::optional<ClearedCompare>& offer() const noexcept {
    return offer_;
  }

  /// Takes every station out of the set, and offers them; nothing, and an
  /// offer that stands goes on, when the set is empty.
  void clear();
  /// Offers nothing any more: what was cleared is of another session.
  void withdraw() { set_offer(std::nullopt); }
  /// Puts back what is offered; nothing without an offer.
  void undo();

 Q_SIGNALS:
  /// offer() changed. It can come inside CompareSet::added, whose listeners
  /// add and remove no member.
  void offerChanged();

 private:
  void set_offer(std::optional<ClearedCompare> offer);

  CompareSet* set_;
  CompareData* data_;
  std::optional<ClearedCompare> offer_;
};

}  // namespace mov::app
