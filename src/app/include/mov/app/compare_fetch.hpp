// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/query.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

/// Where a member's data are. Details' states, without an empty one: a member
/// always names a station. InMemory is a project station, whose series Compare
/// does not show yet (C30).
///
/// Loading holds until the series are displayed: with all of its requests
/// done, the member's display is made on the pool, or waits for its turn.
using MemberState = std::variant<Loading, Ready, Unlisted, NotOffered, InMemory,
                                 Failed, Stalled, Cancelled>;

/// What a member's row says, under the set's measure.
enum class MemberRowKind : std::uint8_t {
  loading,
  ready,     ///< the measure's series has values
  empty,     ///< nothing in the range: no data, or none with a value
  sits_out,  ///< it has data, not of this measure (view::SitsOut says why)
  failed,
  stalled,
  cancelled,
  not_offered,  ///< the query makes no request of it
  unlisted,     ///< a CO-OPS station no catalog lists with a product
  in_memory,    ///< a project station: Compare has no data for it yet
};

[[nodiscard]] MemberRowKind row_kind(const MemberState& state,
                                     view::Measure measure);

/// Whether the row offers Retry: a fetch that ended without data and that
/// another try may help. Not `empty`: the station answered.
[[nodiscard]] constexpr bool can_retry(MemberRowKind kind) noexcept {
  return kind == MemberRowKind::failed or kind == MemberRowKind::stalled or
         kind == MemberRowKind::cancelled;
}

/// The range every member is fetched over.
struct CompareRange {
  /// As it was asked for last: a Latest one stays "the latest 24 hours".
  core::QueryRange asked;
  /// The instants every member is fetched over. They follow `asked` once it
  /// has settled; nullopt until the first have, or when `asked` does not fit a
  /// Time (then every member is NotOffered).
  std::optional<core::TimeRange> resolved;
  friend bool operator==(const CompareRange&, const CompareRange&) = default;
};

/// What a CompareFetch reads. Each must outlive it.
struct CompareFetchSources {
  CompareSet& set;
  const Query& query;
  const DisplaySetting& display;
  const Details& details;
};

/// The data of the compare set's members (docs/chart-design.md §6.3): one
/// StationFetch and one display each. It follows the set by itself, and is
/// told only of a range, a refresh, a Retry and a Cancel.
///
/// **It tells nothing and starts nothing while the set tells.** A member that
/// joins is Loading at once; its fetch starts on the next turn of the event
/// loop. A cache hit or a seed ends inside that start, so every stateChanged
/// comes after all of the set's listeners have heard of the member, and a
/// listener of stateChanged or rangeChanged may add and remove members.
///
/// - **Range.** One for the set, resolved to instants once: when the first
///   member's fetch starts, from the Query's range (or a seed's), and again
///   by set_range() and refresh(). Every member is asked for those instants,
///   whenever it joins or is retried. An empty set has none.
/// - **set_range() waits for range_settle** without another call before it
///   fetches, so the steps of a drag or a picker send one batch. Until then
///   what loads goes on loading, and nothing new starts. Members restart only
///   when the instants changed.
/// - **Seed.** A member whose request over the set's range is the one Details
///   shows the answer of takes Details' series, and sends nothing. The first
///   member then brings Details' range too. A request that Details is still
///   waiting for is sent a second time.
/// - **A changed choice** (CompareSet::choiceChanged) fetches again only when
///   it makes another request of the same range.
/// - **Displays.** A changed DisplaySetting displays the series held again and
///   fetches nothing; the old display stays until the new one lands. At most
///   max_displays are made at once, in slot order: a year of minutes takes
///   about 93 MB to hold and 68 MB more while it is derived
///   (docs/chart-design.md §5.1), so six members stay below about 700 MB.
/// - **Results** are a member's only while its MemberId is here and its
///   display key is the one the result was made for. The key moves on with
///   every start of its fetch too, so an answer to an older request never
///   lands.
/// - **A member that leaves** stops its fetch at once and deletes it on a later
///   turn (StationFetch's class comment). Nothing is told of it here:
///   CompareSet::removed is.
///
/// The members share the request gate with the rest of the app, which admits
/// a few requests per host at a time (fetch::policy); this class adds no limit
/// of its own.
///
/// GUI thread, the Network's.
class CompareFetch : public QObject {
  Q_OBJECT

 public:
  /// How long a range must stand before it is fetched. PROVISIONAL.
  static constexpr std::chrono::milliseconds range_settle{400};
  /// Displays made at once, the superseded ones still running among them.
  static constexpr std::size_t max_displays = 2;

  /// The providers and `clock` must outlive the object.
  CompareFetch(CompareFetchSources sources, FetchProviders providers,
               const Clock& clock, TimerSource& timers,
               QObject* parent = nullptr);
  CompareFetch(const CompareFetch&) = delete;
  CompareFetch& operator=(const CompareFetch&) = delete;
  CompareFetch(CompareFetch&&) = delete;
  CompareFetch& operator=(CompareFetch&&) = delete;
  /// Not from inside its own signals: its fetches are destroyed with it.
  ~CompareFetch() override;

  /// The state of member `id`, or null when it is not in the set. A member is
  /// Loading from the moment the set has it, whichever of the set's listeners
  /// asks first. Good until the next turn or change.
  [[nodiscard]] const MemberState* state(MemberId id) const;

  /// The set's range; nullopt from the last member's leaving until the first
  /// one's fetch starts.
  [[nodiscard]] const std::optional<CompareRange>& range() const noexcept {
    return range_;
  }

  /// Asks for `range`, told at once and fetched once it has settled
  /// (range_settle). Nothing without members: the first one brings its range.
  void set_range(const core::QueryRange& range);
  /// Resolves the range asked for again, now: a Latest one moves on, and every
  /// member is fetched over the new instants. A fixed range stays as it is.
  void refresh();
  /// Fetches member `id` again over the set's range; nothing once it has left.
  void retry(MemberId id);
  /// Ends member `id`'s fetch Cancelled. Nothing when it has left or its data
  /// have come.
  void cancel(MemberId id);

  /// Displays being made on the pool: at most max_displays.
  [[nodiscard]] std::size_t displays_running() const noexcept {
    return displays_running_;
  }

 Q_SIGNALS:
  /// state(id) changed. Told last: a listener may remove the member.
  /// It can come inside DisplaySetting::changed, when the pool is quick.
  void stateChanged(mov::app::MemberId id);
  /// range() changed, but for the last member's leaving, which
  /// CompareSet::removed tells.
  void rangeChanged();

 private:
  /// A display to make as soon as there is room.
  struct DisplayDue {
    Arrival arrival;
    /// Series at hand, which it may share.
    std::optional<DerivedSeries> held;
  };

  struct Entry {
    /// A child of this object; never null.
    StationFetch* fetch;
    MemberState state = Loading{.step = {}, .progress = std::nullopt};
    /// Its fetch starts on the next turn.
    bool start_due = true;
    /// Its choice changed: the next turn sees whether its request did.
    bool choice_due = false;
    /// The request Details answered for it; nullopt when its fetch did.
    std::optional<SentRequest> seeded = std::nullopt;
    /// Which display is its own: a result made for another key is dropped.
    std::uint64_t display_key = 0;
    std::optional<DisplayDue> display_due = std::nullopt;
    /// What the display of display_key derives, while it is made.
    std::optional<Derivation> under_way = std::nullopt;
  };

  void on_added(const Member& member);
  void on_removed(MemberId id);
  void on_choice_changed(MemberId id);
  void on_outcome(MemberId id, const FetchOutcome& outcome);
  void on_display_changed();

  /// The one place where fetches start: what was put off to this turn.
  void run_turn();
  /// Resolves the range asked for, now, and lets every member's fetch start
  /// anew when the instants changed.
  void resolve_range();
  /// The range the first members start with.
  [[nodiscard]] CompareRange first_range() const;
  /// Stops what `id`'s fetch does and lets it start anew on the next turn.
  void put_off_start(MemberId id);
  /// Whether `id`'s choice makes another request than the one answered or
  /// under way.
  [[nodiscard]] bool asks_anew(MemberId id) const;
  void start(MemberId id);
  /// Details' Ready when it answers what `choice` asks over `range`, else null.
  [[nodiscard]] const Ready* seed_for(const view::MemberChoice& choice,
                                      const core::TimeRange& range) const;
  void take_seed(MemberId id, const Ready& seed);
  [[nodiscard]] view::RequestState request_state(
      const view::MemberChoice& choice) const;
  [[nodiscard]] view::EditedRequest adopt(
      MemberId id, const core::StationId<core::provider::Usgs>& station,
      core::usgs::SiteSeries series, core::Time now);

  /// The members' ids in slot order: a copy, for a loop that tells.
  [[nodiscard]] std::vector<MemberId> ids() const;
  [[nodiscard]] Entry* entry(MemberId id);
  /// The display inputs of member `id`, which is in the set.
  [[nodiscard]] DisplayInputs inputs_of(MemberId id) const;
  /// Forgets the displays due and under way for `entry`.
  static void drop_displays(Entry& entry);
  /// Asks for `id`'s display, in place of any due or under way.
  void display(MemberId id, Arrival arrival, std::optional<DerivedSeries> held);
  /// Starts the displays due while there is room.
  void pump_displays();
  /// Starts the first display due in slot order; false when none is.
  bool make_next_display();
  void make_display(MemberId id, DisplayDue due);
  void on_displayed(MemberId id, std::uint64_t key, Arrival arrival,
                    const DisplayInputs& inputs, DisplayResult shown);
  /// Sets the state and tells it. The entry may be gone afterwards.
  void set_state(MemberId id, MemberState state);

  CompareSet* set_;
  const Query* query_;
  const DisplaySetting* display_;
  const Details* details_;
  FetchProviders providers_;
  const Clock* clock_;
  TimerSource* timers_;  ///< for the fetches of members to come
  std::unique_ptr<Timer> turn_timer_;
  std::unique_ptr<Timer> settle_timer_;
  std::map<MemberId, Entry> entries_;
  std::optional<CompareRange> range_;
  std::size_t displays_running_ = 0;
};

}  // namespace mov::app
