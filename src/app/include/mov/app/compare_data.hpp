// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class Details;

/// It has not started: it does on the next turn, or once the range has
/// settled.
struct Waiting {
  friend constexpr bool operator==(Waiting, Waiting) = default;
};
/// Its fetch is under way; it may wait for others (FetchProgress::wait).
struct Fetching {
  FetchProgress progress;
  friend constexpr bool operator==(const Fetching&, const Fetching&) = default;
};
/// Its data are here: its display is made, or waits for its turn.
struct Displaying {
  friend constexpr bool operator==(Displaying, Displaying) = default;
};

/// Where a member's data are. The rest are Details' states, without Empty: a
/// member always names a station. A project station, whose data are in memory,
/// is only ever Waiting, Displaying, Ready, Failed or Cancelled: StationFetch
/// ends it InMemory without a start.
using MemberState =
    std::variant<Waiting, Fetching, Displaying, Ready, Unlisted, NotOffered,
                 Failed, Stalled, Cancelled, HeldBack>;

/// `state` when it is such an end, else nullopt.
[[nodiscard]] std::optional<Unanswered> unanswered(const MemberState& state);

/// How far the newer data are of a member that shows older ones meanwhile.
using OnItsWay = std::variant<Waiting, Fetching, Displaying>;

/// Whether the member is on its way to its first data, or to others than it
/// had. (can_retry, station_fetch.hpp, says whether it has ended without.)
[[nodiscard]] bool can_cancel(const MemberState& state);

/// The line of a member under the set's measure; never null.
struct Drawn {
  std::shared_ptr<const view::ShownSeries> series;
};
/// The station answered, and has nothing in the range, or a project station's
/// file has nothing: no data, or none of the measure with a value.
struct NoValues {
  friend constexpr bool operator==(NoValues, NoValues) = default;
};
/// It has values, but none in the time that the comparison covers. A project
/// station can be in this state too, because its data are its whole file's: a
/// storm of years ago beside a gauge's last day.
struct Elsewhere {
  /// From its first value to its last.
  core::TimeRange values;
  friend constexpr bool operator==(const Elsewhere&,
                                   const Elsewhere&) = default;
};
/// What there is to say of a member: its state, or what its data are under the
/// measure. A station without data is NoValues here though its state is Failed
/// (fetch::NoData), which can_retry goes by.
using MemberStanding =
    std::variant<Waiting, Fetching, Displaying, Drawn, NoValues, Elsewhere,
                 view::SitsOut, Unlisted, NotOffered, Failed, Stalled,
                 Cancelled, HeldBack>;

/// A line without a value in `range` is Elsewhere; nothing is outside nullopt.
[[nodiscard]] MemberStanding standing(
    const MemberState& state, view::SeriesMeasure measure,
    const std::optional<core::TimeRange>& range);
/// `series`, which is not null, or what keeps it from being drawn.
[[nodiscard]] MemberStanding drawn_in(
    std::shared_ptr<const view::ShownSeries> series,
    const std::optional<core::TimeRange>& range);

/// A range that was asked for and has not stood long enough to be fetched.
struct SettlingRange {
  /// As it was asked for: a Latest one is "the latest 24 hours".
  core::QueryRange asked;
  /// The instants the fetched members have data of meanwhile; nullopt before
  /// the first have settled, and when they fit no Time.
  std::optional<core::TimeRange> shown;
  friend bool operator==(const SettlingRange&, const SettlingRange&) = default;
};
/// The range the fetched members (view::is_fetched) are asked over.
struct SettledRange {
  core::QueryRange asked;
  /// Its instants. One that fits no Time has none: every fetched member is
  /// NotOffered.
  std::expected<core::TimeRange, core::RangeOutOfBounds> at;
  friend bool operator==(const SettledRange&, const SettledRange&) = default;
};
using CompareRange = std::variant<SettlingRange, SettledRange>;

/// The range as it was asked for last.
[[nodiscard]] const core::QueryRange& asked_of(const CompareRange& range);
/// The instants the fetched members' data are of, or will be. A project
/// station's data are of its file's instants, so without a fetched member
/// (CompareSet::any_fetched) these instants are no member's.
[[nodiscard]] std::optional<core::TimeRange> instants_of(
    const CompareRange& range);

/// What a CompareData reads. Each must outlive it.
struct CompareDataSources {
  CompareSet& set;
  const Query& query;
  const DisplaySetting& display;
  const Details& details;
  const ProjectLayerListModel& projects;
  /// The open session's answers, which a member takes and sends nothing.
  SavedAnswers& saved;
};

/// The data of the compare set's members (docs/chart-design.md §6.3): one
/// StationFetch and one display each. It follows the set by itself, and is
/// told only of a range, a refresh, a Retry and a Cancel.
///
/// **It emits nothing and starts nothing while the set emits.** A member that
/// joins is Waiting at once; its fetch starts on the next turn of the event
/// loop. A cache hit or a seed ends inside that start, so every stateChanged
/// comes after all of the set's listeners have heard of the member, and a
/// listener of stateChanged or rangeChanged may do anything to the set and to
/// this object but destroy it. The set's own listeners may not call this
/// object's set_range, refresh, retry or cancel, since these emit (asserted).
///
/// **State before signals.** A change to several members is made to all of them
/// before the first signal about it. At every signal the data of each Ready
/// fetched member are of instants_of(range()), but for one that is refreshing()
/// or not_refreshed(): its data are from before.
///
/// **Fetched members** are all but the project stations (view::is_fetched).
///
/// - **A project station** is never fetched: its data are its file's, all of
///   them, whatever the range (ProjectArrival). It starts in
///   the same turn as the others, so it too waits for a range to settle, and
///   then takes Details' display of it or has one made. After that a new range
///   and a refresh leave it as it is, but for the rules on failed and cancelled
///   members, which are the same for all. New settings of its layer
///   (ProjectLayerListModel::settingsChanged) display it again, as new units
///   do.
/// - **Range.** One for the set, resolved to instants once: when the first
///   member's fetch starts, from the Query's range (or a seed's), and again
///   by set_range() and refresh(). Every fetched member is asked for those
///   instants, whenever it joins or is retried. An empty set has none.
/// - **set_range() waits for range_settle** without another call before it
///   fetches, so the steps of a drag or a picker send one batch. Until then
///   what loads goes on loading, and nothing new starts.
/// - **What a range that settled starts again:** every fetched member when its
///   instants changed; and of all members those that failed or stalled, and
///   those whose range was not over when they were fetched, by the session too.
/// - **refresh()** asks the network again for what is shown, a Latest range at
///   the new now. A member that shows data goes on showing them until its newer
///   ones are displayed (refreshing()). The first of these takes the set's
///   range to the new instants. One that gets nothing keeps what it had, and
///   not_refreshed() says why; when nobody gets anything the range stays as it
///   was. Members that failed or were cancelled start with the others. Another
///   refresh does nothing until this one is over (can_refresh()).
/// - **The same goes for whatever asks again for what is shown** over the same
///   instants: a retry() of a member that was not refreshed, a range asked for
///   again, a new catalog.
/// - **Cancel stays:** a member the user cancelled is started again only by
///   retry() and refresh(), not by a new range or a new catalog.
/// - **Seed.** Details may already show the answer to the request that a member
///   would send over the set's range. The member then takes Details' series and
///   sends nothing, unless the user asks for newer data. The first member then
///   brings Details' range too, a Latest one while it is younger than seed_age.
///   A request that Details is still waiting for is sent a second time.
/// - **Saved answers** (SavedAnswers, docs/phase6-design.md §5). A member whose
///   question the open session has the answer to, over the set's instants,
///   takes that and sends nothing. What it asks is then compared by question,
///   so a catalog that lands changes nothing.
/// - **What a session file asks** is limited (SavedAnswers::budget_for): a
///   member can end HeldBack, until the user adds the station, retries it or
///   sets a range.
/// - **"The latest 3 days" are the session's** until a member has data of later
///   ones: restore_range(), or the first member with an answer, gives the set
///   the instants that they were saved with, and the same range asked for again
///   has them again. Once a member, whichever it is, has data of other instants
///   of that range, the session's do not come back.
/// - **refresh() and retry() send a request always**, whatever the session,
///   Details or the providers' cache has. A
///   member without data that gets nothing takes its saved answer over the
///   set's instants, if it has one.
/// - **A changed choice** (CompareSet::choiceChanged) fetches again only when
///   it makes another request of the same range.
/// - **Displays.** A changed DisplaySetting displays the series held again and
///   fetches nothing; the old display stays until the new one lands. At most
///   max_displays are made at once, in slot order, for the memory each takes
///   (docs/chart-design.md §6.3 has the figures).
/// - **Results** are a member's only while its MemberId is here and its
///   display key is the one the result was made for. The key also changes with
///   every start of the member's fetch, so an answer to an older request never
///   lands.
/// - **A member that leaves** stops its fetch at once and deletes it on a later
///   turn (StationFetch's class comment). This class emits nothing for it:
///   CompareSet::removed is the signal.
///
/// The members share the request gate with the rest of the app, which admits
/// a few requests per host at a time (fetch::policy), the selected station's
/// before theirs (fetch::Priority::secondary); this class adds no limit of its
/// own.
///
/// GUI thread, the Network's.
class CompareData : public QObject {
  Q_OBJECT

 public:
  /// How long a range must stand before it is fetched. PROVISIONAL.
  static constexpr std::chrono::milliseconds range_settle{400};
  /// How old Details' Latest range may be, or its data of a range that was not
  /// over yet, for the set to take them. PROVISIONAL.
  static constexpr std::chrono::minutes seed_age{10};
  /// Displays made at once, the superseded ones still running among them.
  static constexpr std::size_t max_displays = 2;

  /// The providers and `clock` must outlive the object.
  CompareData(CompareDataSources sources, FetchProviders providers,
              const Clock& clock, TimerSource& timers,
              QObject* parent = nullptr);
  CompareData(const CompareData&) = delete;
  CompareData& operator=(const CompareData&) = delete;
  CompareData(CompareData&&) = delete;
  CompareData& operator=(CompareData&&) = delete;
  /// Not from inside its own signals: its fetches are destroyed with it.
  ~CompareData() override;

  /// The state of member `id`, or null exactly when it is not in the set. A
  /// member is Waiting from the moment the set has it, whichever of the set's
  /// listeners asks first. Good until the next turn or change.
  [[nodiscard]] const MemberState* state(MemberId id) const;

  /// The time that the comparison covers, and its chart spans. With a member
  /// that is fetched, the instants of range(). With files' stations only
  /// (CompareSet::any_fetched), nullopt: all of their data, as Details shows
  /// them; and for a range that fits no Time.
  [[nodiscard]] std::optional<core::TimeRange> covered() const;
  /// Its row under `measure` over covered(); nullopt when it is not in the set.
  [[nodiscard]] std::optional<MemberStanding> standing_of(
      MemberId id, view::SeriesMeasure measure) const;

  /// How far the newer data of member `id` are, which is Ready with older ones
  /// meanwhile; null when none are on their way. Good until the next turn or
  /// change.
  [[nodiscard]] const OnItsWay* refreshing(MemberId id) const;
  /// How the refresh() or the retry() ended for member `id`, which shows the
  /// data from before; null when it shows what it was asked for. Good until the
  /// next turn or change.
  [[nodiscard]] const Unanswered* not_refreshed(MemberId id) const;
  /// Whether cancel() does something for member `id`: it can_cancel, or is
  /// refreshing.
  [[nodiscard]] bool takes_cancel(MemberId id) const;
  /// Whether retry() does something for member `id`: it can_retry, or is
  /// not_refreshed.
  [[nodiscard]] bool takes_retry(MemberId id) const;
  /// The set's instants while they are the ones that a session was saved with;
  /// nullopt when they are of now, and without a range.
  [[nodiscard]] std::optional<core::TimeRange> session_instants() const;

  /// The set's range; null when the set is empty, and before its first
  /// member's fetch starts. Good until the next turn or change.
  [[nodiscard]] const CompareRange* range() const;

  /// Asks for `range`, told at once and fetched once it has settled
  /// (range_settle). Nothing without members: the first one brings its range.
  void set_range(const core::QueryRange& range);
  /// Takes the range that a session was saved with, settled: its instants are
  /// those of then, not of now. For the members that CompareSet::put_back() has
  /// just brought; nothing without members.
  void restore_range(const core::ResolvedRange& range);
  /// Whether refresh() does something: a member is fetched, and nothing is on
  /// its way, nor is a range that settles yet.
  [[nodiscard]] bool can_refresh() const;
  /// Asks the network for newer data (the class comment), while can_refresh().
  void refresh();
  /// Fetches member `id` again, when it takes_retry: over the set's range, or,
  /// after a refresh that brought nobody anything, over the range as it is now.
  void retry(MemberId id);
  /// Stops what member `id` waits for, when it takes_cancel: it ends Cancelled,
  /// or keeps the data that it was to refresh.
  void cancel(MemberId id);

  /// Displays being made on the pool: at most max_displays.
  [[nodiscard]] std::size_t displays_running() const noexcept {
    return displays_running_;
  }

 Q_SIGNALS:
  /// state(id) changed.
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

  using Display = std::variant<std::monostate, DisplayDue, Derivation>;

  /// Its fetch is to start.
  struct StartDue {
    /// When the data it had arrived, which are out of date: Details may have no
    /// newer ones, and does not seed it then.
    std::optional<core::Time> newer_than = std::nullopt;
    AskFirst first = AskFirst::session;
    /// Of a member that takes its saved answer for want of better:
    /// not_refreshed().
    std::optional<Unanswered> not_refreshed = std::nullopt;
    /// It asks over newer_range_, while there is one.
    bool newer_range = false;
  };
  /// What was asked for it, by its fetch or of Details.
  struct Asked {
    view::RequestState state;
    /// The instants of state's range; nullopt when it has none.
    std::optional<core::TimeRange> range;
    SentRequest sent;
    /// The same with the set's range as it was asked for: `state`'s is its
    /// instants.
    view::Question question;
    AskFirst first;
    /// The session's answer that it took; null when it asked elsewhere.
    SharedAnswer saved;
    std::optional<Unanswered> not_refreshed;
  };
  /// The user cancelled it: nothing is asked until the user asks.
  struct Withdrawn {
    /// Of what was cancelled.
    AskFirst first;
  };
  using Question = std::variant<StartDue, Asked, Withdrawn>;

  /// A member that is Ready with older data asks for newer ones.
  struct Refresh {
    OnItsWay progress;
    /// What the older ones answer.
    Asked before;
  };

  struct Entry {
    /// A child of this object; never null.
    StationFetch* fetch;
    MemberState state = Waiting{};
    /// What its fetch asks: with a `refresh`, for the newer data.
    Question question = StartDue{};
    /// Something only while `state` is Ready.
    std::optional<Refresh> refresh = std::nullopt;
    /// Its choice changed: the next turn sees whether its request did.
    bool choice_due = false;
    /// Which display is its own: a result made for another key is dropped.
    std::uint64_t display_key = 0;
    /// Its display: none, one to make, or the derivation of the one made now.
    Display display = {};
  };
  /// What a member had before a change, to tell of and then to free.
  struct Replaced {
    MemberId id;
    MemberState state;
    Display display;
    bool changed;
  };
  /// What a member that starts again shows until its data come.
  enum class Meanwhile : std::uint8_t {
    nothing,
    what_it_has,  ///< its data, when it is Ready with those of its question
  };

  void on_added(const Member& member);
  void on_removed(MemberId id);
  void on_choice_changed(MemberId id);
  void on_outcome(MemberId id, const FetchOutcome& outcome);
  void on_fetched(MemberId id, const Fetched& fetched);
  void show_project(MemberId id, const view::ProjectStationRef& station);
  /// The units or the zone changed, or the settings of a project layer:
  /// displays every member again whose display is out of date.
  void on_display_changed();

  /// The one place where fetches start: what was put off to this turn.
  void run_turn();
  /// The range when nothing keeps a fetch from starting, else null.
  [[nodiscard]] const SettledRange* settled() const;
  /// Settles the range asked for.
  void settle();
  /// Makes `next` the set's range, and starts again what it says.
  void settle_at(const SettledRange& next);
  /// What a range just settled means for the data that are there: they are of
  /// other instants; the newer ones on their way are of another range.
  struct RangeChange {
    bool moved;
    bool off_course;
  };
  /// Starts member `id` again if the range just settled asks for that.
  [[nodiscard]] std::optional<Replaced> follow_range(MemberId id,
                                                     RangeChange change);
  /// Whether a member's question has an answer over session_range_'s instants.
  [[nodiscard]] bool is_answered_by_session() const;
  /// The session's instants of `asked`, while they are given and a member has
  /// an answer of them; else nullopt.
  [[nodiscard]] std::optional<core::TimeRange> session_at(
      const core::QueryRange& asked) const;
  /// `asked` with the instants that it has now: session_at, else the clock's.
  [[nodiscard]] SettledRange instants_now(const core::QueryRange& asked) const;
  /// Newer data are to be asked for over the range as it is now: newer_range_,
  /// unless a member asks over one already.
  void set_newer_range();
  /// Whether `member` asks over newer_range_ now, or is about to.
  [[nodiscard]] bool asks_newer_range(const Entry& member) const;
  /// The first data over `next`, newer_range_ until then, have come: its
  /// instants are the set's from now on, and who joined over the older ones
  /// starts again. Tells nothing yet.
  [[nodiscard]] std::vector<Replaced> move_range(const SettledRange& next);
  /// After a member that was `ended` asked got nothing: the next turn sees
  /// whether it takes a saved answer.
  void turn_for_saved(AskFirst ended);
  /// Whether `member` was given a saved answer.
  [[nodiscard]] static bool is_saved(const Entry& member);
  /// Whether a member in `state` is fetched anew over the same instants.
  [[nodiscard]] static bool out_of_date(const MemberState& state);
  /// Who is asked first by `question`.
  [[nodiscard]] static AskFirst first_of(const Question& question);
  /// Whether `member` starts again when a range settles over the same instants.
  [[nodiscard]] static bool starts_again(const Entry& member);
  /// The range the first members start with.
  [[nodiscard]] SettledRange first_range() const;
  /// `asked` with the instants of the first answer given to a member's question
  /// over it; nullopt for none, and once newer instants were shown.
  [[nodiscard]] std::optional<core::ResolvedRange> saved_range(
      const core::QueryRange& asked) const;
  /// Whether `id`'s choice makes another request than the one that was made.
  [[nodiscard]] bool asks_anew(MemberId id) const;
  /// Starts member `id` again in this turn, over the same range, when its
  /// choice changed or it is to take its saved answer. Tells nothing yet.
  [[nodiscard]] std::optional<Replaced> start_in_turn(
      MemberId id, const SettledRange& range);
  /// The same for a changed choice.
  [[nodiscard]] std::optional<Replaced> follow_choice(
      MemberId id, Entry& member, const SettledRange& range);
  /// Newer data have come to member `id` than the session has.
  void on_newer(MemberId id);
  /// Starts what is due for member `id`, over `of_set` or newer_range_.
  void start(MemberId id, const SettledRange& of_set);
  /// Details' Ready when it answers what `choice` asks over `range`, else null.
  /// Always null for a project station, which asks nothing: show_project()
  /// looks for its display.
  [[nodiscard]] const Ready* seed_for(
      const view::MemberChoice& choice, const core::TimeRange& range,
      std::optional<core::Time> newer_than) const;
  void take_seed(MemberId id, const Ready& seed);
  /// The session's answer to member `id` over `range`, once it has adopted the
  /// session's series of its USGS site; null for none.
  [[nodiscard]] SharedAnswer answer_for(MemberId id, const SettledRange& range);
  /// Shows member `id` the `saved` answer, which its question has.
  void take_saved(MemberId id, const SharedAnswer& saved);
  /// Details' Ready when it shows `source`, else null.
  [[nodiscard]] const Ready* shown_of(const SeriesSource& source) const;
  [[nodiscard]] view::EditedRequest adopt(
      MemberId id, const core::StationId<core::provider::Usgs>& station,
      core::usgs::SiteSeries series, core::Time now);

  /// The members' ids in slot order: a copy, for a loop that tells.
  [[nodiscard]] std::vector<MemberId> ids() const;
  /// Null for a member that has left, or that nobody has told of yet.
  [[nodiscard]] Entry* entry(MemberId id);
  /// The same of a member that is known to be here: the application ends, with
  /// the id, where it is not.
  [[nodiscard]] Entry& entry_of(MemberId id);
  [[nodiscard]] const Entry& entry_of(MemberId id) const;
  /// The set's member `id`, on the same terms.
  [[nodiscard]] const Member& member_of(MemberId id) const;
  /// Whether `ready` shows member `id` as it is to be shown now.
  [[nodiscard]] bool is_current(MemberId id, const Ready& ready) const;
  /// The display inputs of member `id`, which is in the set.
  [[nodiscard]] DisplayInputs inputs_of(MemberId id) const;
  /// How far `id` is on its way to data: its state, or its refresh's.
  void set_progress(MemberId id, OnItsWay progress);
  /// Member `id` got no data: its state, or not_refreshed().
  void end(MemberId id, const Unanswered& ended);
  /// Member `id` keeps the data that it was to refresh.
  void keep_older(MemberId id, const Unanswered& why);
  /// The data that member `id` waited for, displayed.
  void land(MemberId id, Ready ready);
  /// The data of `id` are here: Displaying, until its display is made.
  void to_display(MemberId id, Arrival arrival,
                  std::optional<DerivedSeries> held);
  /// Takes the display due or under way from `entry`: it lands no more.
  [[nodiscard]] static Display take_display(Entry& entry);
  /// Frees what a display due holds.
  static void drop(Display display);
  /// Puts `id`'s display in line, in place of any due or under way, unless the
  /// one under way will do. pump_displays() then starts it.
  void put_due(MemberId id, Entry& entry, Arrival arrival,
               std::optional<DerivedSeries> held) const;
  /// Starts the displays due while there is room.
  void pump_displays();
  /// Starts the first display due in slot order; false when none is.
  bool make_next_display();
  void make_display(MemberId id, Entry& entry, DisplayDue due);
  void on_displayed(MemberId id, std::uint64_t key, Arrival arrival,
                    const DisplayInputs& inputs, DisplayResult shown);

  /// Sets the state, and tells nothing yet.
  [[nodiscard]] static Replaced replace(MemberId id, Entry& entry,
                                        MemberState state);
  /// Stops what `entry`'s fetch and display do; tells nothing yet.
  [[nodiscard]] static Replaced halt(MemberId id, Entry& entry,
                                     Question question, MemberState state);
  /// Stops them, and has `due` start with the next turn; tells nothing yet.
  [[nodiscard]] static Replaced start_again(MemberId id, Entry& entry,
                                            StartDue due, Meanwhile shows);
  [[nodiscard]] static std::vector<Replaced> one(Replaced replaced);
  /// Tells of what changed, then frees what was replaced. The entries, all of
  /// them, may be gone or changed afterwards.
  void tell(std::vector<Replaced> replaced);
  /// replace() and tell() for one member.
  void set_state(MemberId id, MemberState state);

  CompareSet* set_;
  const Query* query_;
  const DisplaySetting* display_;
  const Details* details_;
  const ProjectLayerListModel* projects_;
  SavedAnswers* saved_;
  FetchProviders providers_;
  const Clock* clock_;
  TimerSource* timers_;  ///< for the fetches of members to come
  std::unique_ptr<Timer> turn_timer_;
  std::unique_ptr<Timer> settle_timer_;
  std::map<MemberId, Entry> entries_;
  std::optional<CompareRange> range_;
  /// A range of the open session with the instants that it was saved with, the
  /// last that the set had.
  std::optional<core::ResolvedRange> session_range_;
  /// The range at the instants that newer data are asked over, until the first
  /// of them come; nullopt when these are the set's own. It may be left over
  /// from a refresh in vain (asks_newer_range).
  std::optional<SettledRange> newer_range_;
  /// The ranges of which this session has had data of other instants than
  /// session_range_'s: they have the clock's from then on.
  std::vector<core::QueryRange> past_session_;
  std::size_t displays_running_ = 0;
};

}  // namespace mov::app
