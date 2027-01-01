// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QtCore/QtTypes>
#include <array>
#include <chrono>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <optional>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_range_field.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compare_undo.hpp"
#include "mov/app/compare_words.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/time.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/peak_against.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// The selected station while the panel is in Compare mode and add() would take
/// it, or would if the set were not full: the row that offers to add it.
struct Candidate {
  view::StationRef station;
  /// The slot it would take; nullopt when the set is full.
  std::optional<view::CompareSlot> slot;
  friend bool operator==(const Candidate&, const Candidate&) = default;
};

/// What a ComparePanel shows and acts on. Each must outlive it.
struct ComparePanelServices {
  CompareSet& set;
  CompareData& data;
  CompareUndo& undo;
  CompareChartFeed& feed;
  /// For the candidate, and for a member's Details.
  Selection& selection;
  Query& query;
  const DisplaySetting& display;
  StationSources stations;
  const Clock& clock;
};

/// The Details card in Compare mode (docs/chart-design.md §7.3), as QML sees
/// it: a row per member of the CompareSet, the candidate row, the measure, the
/// range, the chart, and the words of the header and the footer. Of the
/// comparison it owns the mode, and the field that edits the range
/// (CompareRangeField). The set owns the members, CompareData their data and
/// the range, and CompareChartFeed their lines; each is asked when a row is
/// read, as SeriesListModel asks its Chart. The words are compare_words.hpp's.
///
/// Rows are in slot order. A row is not a slot: with A and C taken, C's row
/// is 1. QML names members by row, checked here; a row that is not there
/// changes nothing.
///
/// - When a layer goes, all its members have left the set before the first
///   of their rows goes. Until its turn comes, such a row still has its
///   letter and color, and nothing of what a member has.
/// - candidateChanged means that candidate() may have changed. It comes only
///   in Compare mode, or as it ends.
/// - The rows follow the set's own signals, so a listener of them adds and
///   removes no member either (CompareSet), nor calls retry() or cancel().
///
/// Opening a scatter plot of marks, which has the same card, ends Compare mode
/// (HwmPlotPanel).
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
  /// Its source and id: "NOAA CO-OPS · 8760922".
  Q_PROPERTY(QString candidateDetail READ candidateDetail NOTIFY
                 candidateChanged FINAL)
  Q_PROPERTY(QString candidateLetter READ candidateLetter NOTIFY
                 candidateChanged FINAL)
  /// Why Add is off: "Compare holds 6 stations. Remove one to add this one.";
  /// empty while it is on.
  Q_PROPERTY(
      QString candidateNote READ candidateNote NOTIFY candidateChanged FINAL)

  /// All stations were removed, and undoClear() brings them back (CompareUndo):
  /// what the card says then, and the Undo button's name.
  Q_PROPERTY(bool canUndoClear READ canUndoClear NOTIFY undoChanged FINAL)
  Q_PROPERTY(QString clearedText READ clearedText NOTIFY undoChanged FINAL)
  Q_PROPERTY(QString undoName READ undoName NOTIFY undoChanged FINAL)

  /// What the chart draws of every member, while the project has no run:
  /// "Observed", "Predicted", "Residual".
  Q_PROPERTY(QStringList measureNames READ measureNames CONSTANT FINAL)
  /// The same and two more for each run, in a group with its name. A row's
  /// place is measureIndex's.
  Q_PROPERTY(
      mov::app::MenuListModel* measureMenu READ measureMenu CONSTANT FINAL)
  Q_PROPERTY(bool hasRuns READ hasRuns NOTIFY measuresChanged FINAL)
  /// "Model · Fine mesh".
  Q_PROPERTY(QString measureText READ measureText NOTIFY measuresChanged FINAL)
  Q_PROPERTY(int measureIndex READ measureIndex WRITE setMeasureIndex NOTIFY
                 measureChanged FINAL)
  /// The set's one range.
  Q_PROPERTY(mov::app::RangeField* range READ range CONSTANT FINAL)
  Q_PROPERTY(mov::app::Chart* chart READ chart CONSTANT FINAL)

  /// The card's title (compare_words::card_title), and the members' names.
  Q_PROPERTY(QString title READ title NOTIFY wordsChanged FINAL)
  Q_PROPERTY(QString memberNames READ memberNames NOTIFY wordsChanged FINAL)
  /// The heading over the chart and its unit; empty without a line.
  Q_PROPERTY(QString chartTitle READ chartTitle NOTIFY wordsChanged FINAL)
  /// The expanded chart's title (compare_words::heading).
  Q_PROPERTY(QString heading READ heading NOTIFY wordsChanged FINAL)
  Q_PROPERTY(QString unitLine READ unitLine NOTIFY wordsChanged FINAL)
  /// Why refresh() does nothing now, for its button: "Data are on their way",
  /// "The data come from a file"; empty when it does.
  Q_PROPERTY(QString refreshNote READ refreshNote NOTIFY wordsChanged FINAL)
  /// "3 of 4 stations loaded", "Refreshing 2 stations", or "1 of 4 stations not
  /// refreshed".
  Q_PROPERTY(QString loadedText READ loadedText NOTIFY wordsChanged FINAL)
  /// "Saved Dec 20, 14:05" while a station shows data of the open session, the
  /// oldest of them; empty otherwise.
  Q_PROPERTY(QString savedText READ savedText NOTIFY wordsChanged FINAL)
  /// Every station has answered what was asked last.
  Q_PROPERTY(bool allLoaded READ allLoaded NOTIFY wordsChanged FINAL)
  /// The chart has a line, shown or hidden.
  Q_PROPERTY(bool hasChart READ hasChart NOTIFY wordsChanged FINAL)
  /// What the chart's place says while no member has a line; empty with one,
  /// and without a member.
  Q_PROPERTY(QString noChartText READ noChartText NOTIFY wordsChanged FINAL)

 public:
  enum Role : int {
    /// The ChartColor of the member's slot, with its letter; QML's role name
    /// is `seriesColor`, as a series' is.
    ColorRole = Qt::UserRole + 1,
    /// The station's name; its id when it has none.
    NameRole,
    /// Where it comes from: "NOAA CO-OPS", or a project layer's file.
    SourceNameRole,
    /// Member::shown.
    ShownRole,
    /// Its RowKind.
    KindRole,
    /// severity_of what the row says, a Severity::Level.
    SeverityRole,
    /// compare_words: second_line, the peak and peak_line, the state by itself,
    /// for a narrow row, and the note.
    DetailRole,
    PeakRole,
    PeakTimeRole,
    /// The peak against the highlighted member's; mostly empty.
    AgainstRole,
    StateTextRole,
    NoteRole,
    /// Its RowAction. One role: the button that shows it goes from Cancel to
    /// Retry with the focus on it.
    ActionRole,
    HighlightedRole,
    /// The row in a sentence, for a screen reader.
    SentenceRole,
  };
  Q_ENUM(Role)

  /// How a row looks.
  enum class RowKind : quint8 {
    Drawn,    ///< it has a line
    Loading,  ///< on its way to data
    NoLine,   ///< it answered, and has nothing to draw: dimmed
    Problem,  ///< its data did not come
  };
  Q_ENUM(RowKind)

  /// What a row's button does: the slot of the same name, but for Load.
  enum class RowAction : quint8 {
    NoAction,
    Retry,
    Cancel,
    ShowRange,  ///< its values are all outside the set's range
    Load,       ///< its data were not asked for yet: retry()
  };
  Q_ENUM(RowAction)

  /// The most that showRange asks of the other stations: a file of decades
  /// would have thousands of requests sent (PROVISIONAL).
  static constexpr std::chrono::days show_at_most{365};

  explicit ComparePanel(ComparePanelServices services,
                        QObject* parent = nullptr);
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
  /// CompareUndo::clear and undo: takes all stations out, and brings them back.
  Q_INVOKABLE void clear();
  Q_INVOKABLE void undoClear();
  [[nodiscard]] bool canUndoClear() const;
  [[nodiscard]] QString clearedText() const;
  [[nodiscard]] QString undoName() const;
  Q_INVOKABLE void setShown(int row, bool shown);
  /// CompareData::refresh.
  Q_INVOKABLE void refresh();
  /// CompareData::retry and cancel of the row's member.
  Q_INVOKABLE void retry(int row);
  Q_INVOKABLE void cancel(int row);
  /// Sets the set's range to the time that the row's values cover, when they
  /// are all outside it, or to the last show_at_most of it.
  Q_INVOKABLE void showRange(int row);
  /// Highlights the row's member, or none when it is the one.
  Q_INVOKABLE void toggleHighlight(int row);
  /// Undoes the toggleHighlight before it: it was a double click's first click.
  Q_INVOKABLE void takeBackHighlight();
  /// Selects the row's station and flies to it, with the member's choice, so
  /// that Details shows the datum the row showed; then ends Compare mode.
  Q_INVOKABLE void openDetails(int row);

  [[nodiscard]] bool comparing() const noexcept { return comparing_; }
  /// Changes neither the set nor the selection.
  void setComparing(bool comparing);
  /// Closes the card: ends Compare mode and clears the selection. The set
  /// stays.
  Q_INVOKABLE void close();
  /// Worked out when asked, so it is never behind the selection or the set.
  [[nodiscard]] std::optional<Candidate> candidate() const;
  [[nodiscard]] bool hasCandidate() const;
  [[nodiscard]] QString candidateName() const;
  [[nodiscard]] QString candidateDetail() const;
  [[nodiscard]] QString candidateLetter() const;
  [[nodiscard]] QString candidateNote() const;
  /// CompareSet::add of the candidate's station; nothing without one.
  Q_INVOKABLE void addCandidate();

  [[nodiscard]] static QStringList measureNames();
  [[nodiscard]] int measureIndex() const;
  /// An index outside the menu is ignored.
  void setMeasureIndex(int index);
  [[nodiscard]] MenuListModel* measureMenu() noexcept { return &measure_menu_; }
  [[nodiscard]] bool hasRuns() const;
  [[nodiscard]] QString measureText() const;
  [[nodiscard]] RangeField* range() noexcept { return &range_; }
  [[nodiscard]] Chart* chart() const noexcept { return feed_->chart(); }
  [[nodiscard]] QString title() const;
  [[nodiscard]] QString memberNames() const;
  [[nodiscard]] QString chartTitle() const;
  [[nodiscard]] QString heading() const;
  [[nodiscard]] QString unitLine() const;
  [[nodiscard]] QString refreshNote() const;
  [[nodiscard]] QString loadedText() const;
  [[nodiscard]] QString savedText() const;
  [[nodiscard]] bool allLoaded() const;
  [[nodiscard]] bool hasChart() const;
  [[nodiscard]] QString noChartText() const;

  /// Why the data of member `id` did not come, or no newer ones, as its row
  /// says; empty when they did, for one that has left, and after a Cancel of a
  /// refresh.
  [[nodiscard]] QString problem_text(MemberId id) const;

  /// Has the card tell a screen reader `text`.
  void announce(const QString& text) { Q_EMIT announced(text); }

 Q_SIGNALS:
  void countChanged();
  void comparingChanged();
  void candidateChanged();
  void undoChanged();
  void measureChanged();
  /// Other measures are offered, another one is chosen, or a run has another
  /// name.
  void measuresChanged();
  void wordsChanged();
  /// `text` is to be announced, politely.
  void announced(const QString& text);

 private:
  /// Who a row is, which never changes while the member stays. The row's own
  /// copy, since a model still answers for a row that is about to go, and the
  /// member has left the set by then.
  struct Row {
    MemberId id;
    view::CompareSlot slot;
    view::StationRef station;
  };
  /// A comparison of two lines' peaks, and what it was made of. Each text of a
  /// row asks for it, and it reads all values of both: 0.6 ms for two gauges
  /// with a year of them, 22 ms for all texts of six rows.
  struct ToldPeak {
    std::weak_ptr<const view::ShownSeries> series;
    std::weak_ptr<const view::ShownSeries> other;
    std::optional<core::TimeRange> within;
    std::optional<view::PeakComparison> peak;
  };

  /// Connects the rows and the words to what they are made of.
  void follow();
  void on_added(const Member& member, view::CompareSlot slot);
  void on_removed(const Member& member);
  /// Row `id` changed in `roles`; all of them for none.
  void tell_row(MemberId id, const QList<int>& roles = {});
  /// The same of every row.
  void tell_rows(const QList<int>& roles = {});
  /// candidateChanged in Compare mode; outside it there is none to change.
  void tell_candidate();
  /// The row at `row`; null when it is not there.
  [[nodiscard]] const Row* at(int row) const noexcept;
  /// How many rows are of one of `kinds`.
  [[nodiscard]] std::size_t count_of(
      std::initializer_list<RowKind> kinds) const;
  /// How many members wait for newer data than they show.
  [[nodiscard]] std::size_t refreshing() const;
  /// How many show their data from before, since a refresh brought them nothing
  /// or was cancelled.
  [[nodiscard]] std::size_t not_refreshed() const;
  /// How many members have answered, with a line or without.
  [[nodiscard]] std::size_t answered() const;
  [[nodiscard]] QVariant member_data(const Row& row, const Member& member,
                                     int role) const;
  [[nodiscard]] MemberStanding standing_of(const Row& row) const;
  [[nodiscard]] compare_words::RowText text_of(const Row& row,
                                               const Member& member) const;
  /// The peak of `row`'s line against that of the highlighted member; nullopt
  /// for that one, and where the two have none to compare.
  [[nodiscard]] std::optional<compare_words::AgainstHighlighted>
  against_highlighted(const Row& row, const MemberStanding& standing) const;
  /// view::peak_against in the set's range, from told_peaks_ where the lines
  /// and the range are still those.
  [[nodiscard]] std::optional<view::PeakComparison> peak_against(
      const Row& row, const std::shared_ptr<const view::ShownSeries>& series,
      const std::shared_ptr<const view::ShownSeries>& other) const;
  /// The station of the run whose line `id` has under a run's own measure;
  /// nullptr of any other line.
  [[nodiscard]] const view::ProjectStationRef* model_station(MemberId id) const;
  /// The measure that the chart shows.
  [[nodiscard]] compare_words::NamedMeasure charted() const;
  /// Brings the menu to the measures as they are now, and tells.
  void tell_measures();

  CompareSet* set_;
  CompareData* data_;
  CompareUndo* undo_;
  CompareChartFeed* feed_;
  Selection* selection_;
  Query* query_;
  const DisplaySetting* display_;
  const Clock* clock_;
  StationSources stations_;
  CompareRangeField range_;
  std::vector<Row> rows_;
  /// By a row's slot.
  mutable std::array<std::optional<ToldPeak>, view::CompareSlot::count>
      told_peaks_;
  MenuListModel measure_menu_;
  bool comparing_ = false;
  /// The highlighted member before the last toggleHighlight.
  std::optional<MemberId> highlight_before_;
};

}  // namespace mov::app
