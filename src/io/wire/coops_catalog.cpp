// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/wire/coops_catalog.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <expected>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/detail/station_catalog_text.hpp"
#include "mov/io/read.hpp"
#include "mov/io/warning.hpp"
#include "mov/io/wire/coops.hpp"

namespace mov::io::wire::coops {

namespace {

using StationId = core::StationId<core::provider::Coops>;

core::coops::Predictions predictions_of(PredictionType type) noexcept {
  switch (type) {
    case PredictionType::harmonic:
      return core::coops::Predictions::any_interval;
    case PredictionType::subordinate:
      break;
  }
  return core::coops::Predictions::hilo_only;
}

// The days both ranges cover between them: the earliest known first day and
// the latest last one (ongoing when either is).
core::ValidRange joined(const core::ValidRange& a, const core::ValidRange& b) {
  std::optional<std::chrono::sys_days> first = a.first();
  if (const auto other = b.first()) {
    first = std::min(first.value_or(*other), *other);
  }
  std::optional<std::chrono::sys_days> last;
  const auto a_last = a.last();
  const auto b_last = b.last();
  if (a_last and b_last) {
    last = std::max(*a_last, *b_last);
  }
  // first <= one of the lasts <= their maximum: never inverted.
  return core::ValidRange::make({.first = first, .last = last}).value_or(a);
}

// Whether two lists describe one station differently: its name, or its
// position as a catalog holds it (rounded, so a list's extra digits do not
// count).
bool differ(const core::StationText& a_name, core::Location a_at,
            const core::StationText& b_name, core::Location b_at) {
  return a_name != b_name or
         detail::catalog::canonical(a_at) != detail::catalog::canonical(b_at);
}

// Whether two tide-prediction records list one station differently: one
// usable and the other not, or both usable and differ() would say so.
bool differ(const std::expected<Listing, ListingFault>& a,
            const std::expected<Listing, ListingFault>& b) {
  if (a.has_value() != b.has_value()) {
    return true;
  }
  return a.has_value() and differ(a->name, a->location, b->name, b->location);
}

// station_skipped subjects by ListingFault: the parser's for the same faults.
constexpr std::array listing_fault_tokens{std::string_view{"name"},
                                          std::string_view{"position"}};
static_assert(listing_fault_tokens.size() ==
              std::to_underlying(ListingFault::position) + 1U);

// A harmonic station in no other list: its listing and predictions, no
// dates, sensors or datums yet.
CatalogEntry prediction_only(const StationId& id, const Listing& listing) {
  return CatalogEntry{
      .station = {.id = id,
                  .name = listing.name,
                  .location = listing.location,
                  .validity = {}},
      .caps = {.observed = {},
               .met = {},
               .air_gap = false,
               .predictions = core::coops::Predictions::any_interval,
               .datums = std::nullopt,
               .datums_offered = {}}};
}

// A station that offers no product: no active water-level, met or air-gap
// sensor and no tide predictions.
bool offers_nothing(const core::Capabilities<core::provider::Coops>& caps) {
  return caps.observed.empty() and caps.met.empty() and not caps.air_gap and
         caps.predictions == core::coops::Predictions::none;
}

// merge_station_lists in its steps: the gauges, then the tide-prediction
// list, then what is kept and the warnings.
class Merge {
 public:
  void add_gauges(const CatalogLists& lists) {
    for (const auto* list : {&lists.water_levels, &lists.met, &lists.air_gap}) {
      for (const StationRecord& r : *list) {
        add_gauge(r);
      }
    }
  }

  void add_predictions(const std::vector<PredictionStation>& list) {
    for (const auto& [id, p] : first_records(list)) {
      if (const auto e = entries_.find(id); e != entries_.end()) {
        e->second.caps.predictions = predictions_of(p->type);
      } else if (p->type == PredictionType::subordinate) {
        // High and low waters only, which v5.0 refuses at every interval.
        ++subordinate_only_;
      } else if (not p->listing) {
        // No usable name or position to show it by.
        ++unlisted_.at(std::to_underlying(p->listing.error()));
      } else {
        entries_.try_emplace(id, prediction_only(id, *p->listing));
      }
    }
  }

  [[nodiscard]] Read<std::vector<CatalogEntry>> merged() && {
    Read<std::vector<CatalogEntry>> out;
    out.value.reserve(entries_.size());
    std::size_t idle = 0;
    for (auto& [id, entry] : entries_) {
      if (offers_nothing(entry.caps)) {
        ++idle;
      } else {
        out.value.push_back(std::move(entry));
      }
    }
    report_disagreeing(out);
    append_if_counted(out.warnings, {.code = WarningCode::station_skipped,
                                     .subject = "no_active_sensor",
                                     .count = idle});
    append_if_counted(out.warnings, {.code = WarningCode::station_skipped,
                                     .subject = "subordinate_only",
                                     .count = subordinate_only_});
    for (const auto [token, count] :
         std::views::zip(listing_fault_tokens, unlisted_)) {
      append_if_counted(out.warnings, {.code = WarningCode::station_skipped,
                                       .subject = std::string{token},
                                       .count = count});
    }
    return out;
  }

 private:
  void add_gauge(const StationRecord& r) {
    const auto [at, inserted] = entries_.try_emplace(
        r.station.id, CatalogEntry{.station = r.station, .caps = {}});
    core::GaugeStation<core::provider::Coops>& station = at->second.station;
    if (not inserted) {
      if (differ(station.name, station.location, r.station.name,
                 r.station.location)) {
        disagree_.insert(r.station.id);
      }
      station.validity = joined(station.validity, r.station.validity);
    }
    core::Capabilities<core::provider::Coops>& caps = at->second.caps;
    caps.observed = caps.observed | r.observed;
    caps.met = caps.met | r.met;
    caps.air_gap = caps.air_gap or r.air_gap;
    caps.datums_offered = caps.datums_offered | r.datums;
  }

  // Each id's first record in the tide-prediction list. A later record
  // disagrees when it gives another type, or, for a station in no other
  // list (whose listing the catalog keeps), another listing.
  std::map<StationId, const PredictionStation*, std::less<>> first_records(
      const std::vector<PredictionStation>& list) {
    std::map<StationId, const PredictionStation*, std::less<>> first;
    for (const PredictionStation& p : list) {
      const auto [at, inserted] = first.try_emplace(p.id, &p);
      const PredictionStation& kept = *at->second;
      if (not inserted and
          (kept.type != p.type or
           (not entries_.contains(p.id) and differ(kept.listing, p.listing)))) {
        disagree_.insert(p.id);
      }
    }
    return first;
  }

  // One warning for the stations kept that disagree: both ranges are
  // sorted by id.
  void report_disagreeing(Read<std::vector<CatalogEntry>>& out) const {
    std::vector<StationId> disagreeing;
    std::ranges::set_intersection(
        disagree_,
        out.value | std::views::transform(
                        [](const CatalogEntry& e) -> const StationId& {
                          return e.station.id;
                        }),
        std::back_inserter(disagreeing));
    if (not disagreeing.empty()) {
      out.warnings.push_back(
          {.code = WarningCode::station_lists_disagree,
           .subject = std::string{disagreeing.front().value()},
           .count = disagreeing.size()});
    }
  }

  std::map<StationId, CatalogEntry, std::less<>> entries_;
  std::set<StationId, std::less<>> disagree_;
  std::size_t subordinate_only_ = 0;
  std::array<std::size_t, listing_fault_tokens.size()> unlisted_{};
};

}  // namespace

Read<std::vector<CatalogEntry>> merge_station_lists(const CatalogLists& lists) {
  Merge merge;
  merge.add_gauges(lists);
  merge.add_predictions(lists.tide_predictions);
  return std::move(merge).merged();
}

CatalogEntry with_datums(CatalogEntry entry, const StationDatums& datums) {
  entry.caps.datums_offered = entry.caps.datums_offered | datums.offered;
  entry.caps.datums = datums.table;
  return entry;
}

}  // namespace mov::io::wire::coops
