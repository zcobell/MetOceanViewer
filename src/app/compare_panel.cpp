// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_panel.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QLocale>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QVariant>
#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>

#include "mov/app/chart.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compare_undo.hpp"
#include "mov/app/compare_words.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details_words.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/list_row.hpp"
#include "mov/app/query.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] ComparePanel::RowKind kind_of(const MemberStanding& row) {
  using enum ComparePanel::RowKind;
  return std::visit(
      core::Overloaded{[](const mov::app::Drawn&) { return Drawn; },
                       [](const Waiting&) { return Loading; },
                       [](const Fetching&) { return Loading; },
                       [](const Displaying&) { return Loading; },
                       [](const NoValues&) { return NoLine; },
                       [](const Elsewhere&) { return NoLine; },
                       [](const view::SitsOut&) { return NoLine; },
                       [](const Unlisted&) { return Problem; },
                       [](const NotOffered&) { return Problem; },
                       [](const Failed&) { return Problem; },
                       [](const Stalled&) { return Problem; },
                       [](const Cancelled&) { return Problem; },
                       [](const HeldBack&) { return Problem; }},
      row);
}

/// What can be done for member `id` of `data`, whose row says `row`.
[[nodiscard]] ComparePanel::RowAction action_of(const CompareData& data,
                                                MemberId id,
                                                const MemberStanding& row) {
  using enum ComparePanel::RowAction;
  if (data.takes_retry(id)) {
    return std::holds_alternative<HeldBack>(row) ? Load : Retry;
  }
  if (data.takes_cancel(id)) {
    return Cancel;
  }
  return std::holds_alternative<Elsewhere>(row) ? ShowRange : NoAction;
}

}  // namespace

ComparePanel::ComparePanel(ComparePanelServices services, QObject* parent)
    : QAbstractListModel{parent},
      set_{&services.set},
      data_{&services.data},
      undo_{&services.undo},
      feed_{&services.feed},
      selection_{&services.selection},
      query_{&services.query},
      display_{&services.display},
      clock_{&services.clock},
      stations_{services.stations},
      range_{services.set, services.data, services.query, services.clock,
             services.display} {
  rows_ = core::filter_map(
      std::views::zip(view::CompareSlot::all, set_->members()),
      [](const auto& place) {
        const auto& [slot, member] = place;
        return member ? std::optional{Row{
                            .id = member->id,
                            .slot = slot,
                            .station = view::station_of(member->choice)}}
                      : std::nullopt;
      });
  follow();
}

ComparePanel::~ComparePanel() = default;

void ComparePanel::follow() {
  QObject::connect(set_, &CompareSet::added, this, &ComparePanel::on_added);
  QObject::connect(set_, &CompareSet::removed, this, &ComparePanel::on_removed);
  QObject::connect(set_, &CompareSet::shownChanged, this, [this](MemberId id) {
    tell_row(id, {ShownRole, SentenceRole});
  });
  QObject::connect(set_, &CompareSet::highlightedChanged, this,
                   [this] { tell_rows({HighlightedRole, SentenceRole}); });
  QObject::connect(set_, &CompareSet::choiceChanged, this,
                   [this](MemberId id) { tell_row(id); });
  QObject::connect(undo_, &CompareUndo::offerChanged, this,
                   &ComparePanel::undoChanged);
  QObject::connect(data_, &CompareData::stateChanged, this,
                   [this](MemberId id) {
                     tell_row(id);
                     Q_EMIT wordsChanged();
                   });
  QObject::connect(feed_, &CompareChartFeed::measureChanged, this, [this] {
    tell_rows();
    Q_EMIT measureChanged();
    Q_EMIT wordsChanged();
  });
  QObject::connect(feed_->chart(), &Chart::contentChanged, this,
                   &ComparePanel::wordsChanged);
  const auto tell_range = [this] {
    range_.set_charted(feed_->chart()->content().span());
  };
  tell_range();
  QObject::connect(feed_->chart(), &Chart::contentChanged, this, tell_range);
  // Who has a value in covered(), and whose data end before it does.
  QObject::connect(data_, &CompareData::rangeChanged, this, [this] {
    tell_rows();
    Q_EMIT wordsChanged();
  });
  // Times, days, and which day today is.
  QObject::connect(display_, &DisplaySetting::zoneChanged, this, [this] {
    tell_rows({PeakTimeRole, NoteRole, SentenceRole});
    Q_EMIT wordsChanged();
  });
  QObject::connect(selection_, &Selection::changed, this,
                   &ComparePanel::tell_candidate);
  const auto on_names = [this] {
    tell_rows({NameRole, SentenceRole});
    tell_candidate();
    Q_EMIT wordsChanged();
  };
  QObject::connect(&stations_.catalogs, &StationLayers::installed, this,
                   on_names);
  if (stations_.answers != nullptr) {
    QObject::connect(stations_.answers, &SavedAnswers::replaced, this,
                     on_names);
  }
}

// ---- The rows ----

int ComparePanel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : count();
}

QVariant ComparePanel::data(const QModelIndex& index, int role) const {
  if (not is_row_of(*this, index)) {
    return {};
  }
  const Row& row = rows_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case ColorRole:
      return QVariant::fromValue(ChartColor{row.slot});
    case NameRole:
      return facts_of(stations_, row.station).name;
    case SourceNameRole:
      return facts_of(stations_, row.station).label;
    default: {
      const Member* const member = set_->find(row.id);
      return member != nullptr ? member_data(row, *member, role) : QVariant{};
    }
  }
}

QVariant ComparePanel::member_data(const Row& row, const Member& member,
                                   int role) const {
  const bool highlighted = set_->highlighted() == member.id;
  switch (role) {
    case ShownRole:
      return member.shown;
    case HighlightedRole:
      return highlighted;
    case KindRole:
      return QVariant::fromValue(kind_of(standing_of(row)));
    case SeverityRole:
      return QVariant::fromValue(severity_of(standing_of(row)));
    case ActionRole:
      return QVariant::fromValue(action_of(*data_, row.id, standing_of(row)));
    case DetailRole:
      return compare_words::second_line(text_of(row, member));
    case PeakRole:
      return text_of(row, member).peak;
    case PeakTimeRole:
      return compare_words::peak_line(text_of(row, member));
    case StateTextRole:
      return text_of(row, member).state;
    case NoteRole:
      return text_of(row, member).note;
    case SentenceRole:
      return compare_words::row_sentence(
          letter_of(row.slot), facts_of(stations_, row.station).name,
          text_of(row, member), member.shown, highlighted);
    default:
      return {};
  }
}

MemberStanding ComparePanel::standing_of(const Row& row) const {
  // None for a member that has left, whose row is still to go: a removed
  // layer's leave together, before the first of their rows.
  return data_->standing_of(row.id, feed_->measure())
      .value_or(MemberStanding{Waiting{}});
}

compare_words::RowText ComparePanel::text_of(const Row& row,
                                             const Member& member) const {
  const view::StationChoice choice = view::station_choice(member.choice);
  const std::optional<core::TimeRange> covered = data_->covered();
  const QTimeZone zone = display_->time_zone();
  const core::Time now = clock_->now();
  const OnItsWay* const newer = data_->refreshing(row.id);
  const Unanswered* const in_vain = data_->not_refreshed(row.id);
  return compare_words::row_text(
      {.standing = standing_of(row),
       .range = covered,
       .measure = feed_->measure(),
       .source = facts_of(stations_, row.station).label,
       .published = view::published(choice),
       .cut_at_today =
           covered and view::cut_at_today(choice, day_in(zone, covered->end()),
                                          day_in(zone, now)),
       .refreshing = newer != nullptr ? std::optional{*newer} : std::nullopt,
       .not_refreshed =
           in_vain != nullptr ? std::optional{*in_vain} : std::nullopt,
       .gone = member.gone},
      QLocale{}, zone, now);
}

QString ComparePanel::problem_text(MemberId id) const {
  const auto row = std::ranges::find(rows_, id, &Row::id);
  const Member* const member = set_->find(id);
  if (row == rows_.end() or member == nullptr) {
    return {};
  }
  if (const Unanswered* const in_vain = data_->not_refreshed(id)) {
    return std::holds_alternative<Cancelled>(*in_vain)
               ? QString{}
               : text_of(*row, *member).note;
  }
  if (kind_of(standing_of(*row)) != RowKind::Problem) {
    return {};
  }
  return text_of(*row, *member).state;
}

QHash<int, QByteArray> ComparePanel::roleNames() const {
  return {{ColorRole, "seriesColor"},
          {NameRole, "name"},
          {SourceNameRole, "sourceName"},
          {ShownRole, "shown"},
          {KindRole, "kind"},
          {SeverityRole, "severity"},
          {DetailRole, "detail"},
          {PeakRole, "peak"},
          {PeakTimeRole, "peakTime"},
          {StateTextRole, "stateText"},
          {NoteRole, "note"},
          {ActionRole, "action"},
          {HighlightedRole, "highlighted"},
          {SentenceRole, "sentence"}};
}

const ComparePanel::Row* ComparePanel::at(int row) const noexcept {
  return row >= 0 and row < count() ? &rows_[static_cast<std::size_t>(row)]
                                    : nullptr;
}

void ComparePanel::remove(int row) {
  if (const Row* const asked = at(row)) {
    set_->remove(asked->id);
  }
}

void ComparePanel::clear() { undo_->clear(); }

void ComparePanel::undoClear() { undo_->undo(); }

bool ComparePanel::canUndoClear() const { return undo_->offer().has_value(); }

QString ComparePanel::clearedText() const {
  const std::optional<ClearedCompare>& cleared = undo_->offer();
  return cleared ? compare_words::all_taken_out(cleared->taken_out())
                 : QString{};
}

QString ComparePanel::undoName() const {
  const std::optional<ClearedCompare>& cleared = undo_->offer();
  return cleared ? compare_words::undo_name(cleared->left()) : QString{};
}

void ComparePanel::setShown(int row, bool shown) {
  if (const Row* const asked = at(row)) {
    set_->set_shown(asked->id, shown);
  }
}

void ComparePanel::refresh() { data_->refresh(); }

void ComparePanel::retry(int row) {
  if (const Row* const asked = at(row)) {
    data_->retry(asked->id);
  }
}

void ComparePanel::cancel(int row) {
  if (const Row* const asked = at(row)) {
    data_->cancel(asked->id);
  }
}

void ComparePanel::showRange(int row) {
  const Row* const asked = at(row);
  if (asked == nullptr) {
    return;
  }
  const MemberStanding shown = standing_of(*asked);
  if (const auto* const elsewhere = std::get_if<Elsewhere>(&shown)) {
    // The last of them: a gauge beside a file of decades would else be asked
    // for decades.
    const core::TimeRange& values = elsewhere->values;
    const core::Time begin =
        std::max(values.begin(), values.end() - show_at_most);
    data_->set_range(core::Between{
        .range = core::TimeRange::make(begin, values.end()).value_or(values)});
  }
}

void ComparePanel::toggleHighlight(int row) {
  if (const Row* const asked = at(row)) {
    highlight_before_ = set_->highlighted();
    set_->highlight(highlight_before_ == asked->id ? std::nullopt
                                                   : std::optional{asked->id});
  }
}

void ComparePanel::takeBackHighlight() { set_->highlight(highlight_before_); }

void ComparePanel::openDetails(int row) {
  const Row* const asked = at(row);
  const Member* const member =
      asked != nullptr ? set_->find(asked->id) : nullptr;
  if (member == nullptr) {
    return;
  }
  const view::StationRef station = asked->station;
  query_->start_with(member->choice);
  selection_->select(station, Selection::Reveal::fly_to);
  setComparing(false);
}

void ComparePanel::on_added(const Member& member, view::CompareSlot slot) {
  const auto after = std::ranges::lower_bound(rows_, slot, {}, &Row::slot);
  const auto row = static_cast<int>(std::distance(rows_.begin(), after));
  beginInsertRows({}, row, row);
  rows_.insert(after, Row{.id = member.id,
                          .slot = slot,
                          .station = view::station_of(member.choice)});
  endInsertRows();
  tell_rows();  // covered() is the fetched members', once there is one
  Q_EMIT countChanged();
  Q_EMIT wordsChanged();
  tell_candidate();
}

void ComparePanel::on_removed(const Member& member) {
  const auto gone = std::ranges::find(rows_, member.id, &Row::id);
  const auto row = static_cast<int>(std::distance(rows_.begin(), gone));
  beginRemoveRows({}, row, row);
  rows_.erase(gone);
  endRemoveRows();
  tell_rows();  // covered() is of all of the files' data without a fetched one
  Q_EMIT countChanged();
  Q_EMIT wordsChanged();
  tell_candidate();
}

void ComparePanel::tell_row(MemberId id, const QList<int>& roles) {
  // A listener before this one may have taken the member out (CompareData).
  const auto found = std::ranges::find(rows_, id, &Row::id);
  if (found != rows_.end()) {
    const QModelIndex changed =
        index(static_cast<int>(std::distance(rows_.begin(), found)));
    Q_EMIT dataChanged(changed, changed, roles);
  }
}

void ComparePanel::tell_rows(const QList<int>& roles) {
  if (count() > 0) {
    Q_EMIT dataChanged(index(0), index(count() - 1), roles);
  }
}

// ---- The mode and the candidate ----

void ComparePanel::setComparing(bool comparing) {
  if (comparing_ == comparing) {
    return;
  }
  comparing_ = comparing;
  Q_EMIT comparingChanged();
  Q_EMIT candidateChanged();
}

void ComparePanel::close() {
  setComparing(false);
  selection_->clear();
}

void ComparePanel::tell_candidate() {
  if (comparing_) {
    Q_EMIT candidateChanged();
  }
}

std::optional<Candidate> ComparePanel::candidate() const {
  const std::optional<view::StationRef> selected = selection_->station();
  if (not comparing_ or not selected) {
    return std::nullopt;
  }
  const auto place = set_->place_for(*selected);
  if (place) {
    return Candidate{.station = *selected, .slot = *place};
  }
  if (place.error() == AddRefused::full) {
    return Candidate{.station = *selected, .slot = std::nullopt};
  }
  return std::nullopt;
}

bool ComparePanel::hasCandidate() const { return candidate().has_value(); }

QString ComparePanel::candidateName() const {
  const auto offered = candidate();
  return offered ? facts_of(stations_, offered->station).name : QString{};
}

QString ComparePanel::candidateDetail() const {
  const auto offered = candidate();
  if (not offered) {
    return {};
  }
  const StationFacts facts = facts_of(stations_, offered->station);
  return facts.id == facts.name
             ? facts.label
             : QStringLiteral("%1 · %2").arg(facts.label, facts.id);
}

QString ComparePanel::candidateLetter() const {
  const auto offered = candidate();
  return offered and offered->slot ? letter_of(*offered->slot) : QString{};
}

QString ComparePanel::candidateNote() const {
  const auto offered = candidate();
  return offered and not offered->slot
             ? QStringLiteral("%1. Remove one to add this one.")
                   .arg(compare_words::full())
             : QString{};
}

void ComparePanel::addCandidate() {
  if (const auto offered = candidate()) {
    set_->add(offered->station);  // when full, the set tells that it refused
  }
}

// ---- The bar, the chart and the words ----

QStringList ComparePanel::measureNames() {
  return to_list(view::measures |
                 std::views::transform(&compare_words::measure_name));
}

int ComparePanel::measureIndex() const {
  return static_cast<int>(
      std::distance(view::measures.begin(),
                    std::ranges::find(view::measures, feed_->measure())));
}

void ComparePanel::setMeasureIndex(int index) {
  if (index >= 0 and std::cmp_less(index, view::measures.size())) {
    feed_->set_measure(view::measures[static_cast<std::size_t>(index)]);
  }
}

QString ComparePanel::title() const {
  return compare_words::card_title(feed_->chart()->content(), feed_->measure(),
                                   rows_.size());
}

QString ComparePanel::memberNames() const {
  const auto names = rows_ | std::views::transform([this](const Row& row) {
                       return facts_of(stations_, row.station).name;
                     });
  return QStringList{names.begin(), names.end()}.join(QStringLiteral(", "));
}

QString ComparePanel::chartTitle() const {
  return compare_words::chart_title(feed_->chart()->content(),
                                    feed_->measure());
}

QString ComparePanel::heading() const {
  const ChartContent& content = feed_->chart()->content();
  return compare_words::heading(content, content.panes(PaneLayout::overlay),
                                feed_->measure());
}

QString ComparePanel::unitLine() const {
  return compare_words::unit_line(feed_->chart()->content());
}

std::size_t ComparePanel::count_of(std::initializer_list<RowKind> kinds) const {
  return static_cast<std::size_t>(
      std::ranges::count_if(rows_, [this, kinds](const Row& row) {
        const auto shown = data_->standing_of(row.id, feed_->measure());
        return shown and std::ranges::contains(kinds, kind_of(*shown));
      }));
}

std::size_t ComparePanel::answered() const {
  return count_of({RowKind::Drawn, RowKind::NoLine});
}

std::size_t ComparePanel::refreshing() const {
  return static_cast<std::size_t>(std::ranges::count_if(
      rows_,
      [this](const Row& row) { return data_->refreshing(row.id) != nullptr; }));
}

std::size_t ComparePanel::not_refreshed() const {
  return static_cast<std::size_t>(
      std::ranges::count_if(rows_, [this](const Row& row) {
        return data_->not_refreshed(row.id) != nullptr;
      }));
}

QString ComparePanel::refreshNote() const {
  if (data_->can_refresh()) {
    return {};
  }
  const QString range = range_.rangeNote();
  return range.isEmpty() ? data_on_their_way() : range;
}

QString ComparePanel::loadedText() const {
  if (const std::size_t waiting = refreshing(); waiting > 0) {
    return compare_words::refreshing(waiting);
  }
  if (const std::size_t older = not_refreshed(); older > 0) {
    return compare_words::not_refreshed(older, rows_.size());
  }
  return compare_words::loaded(answered(), rows_.size());
}

QString ComparePanel::savedText() const {
  const auto fetched = core::filter_map(rows_, [this](const Row& row) {
    const MemberState* const state = data_->state(row.id);
    const auto* const ready =
        state != nullptr ? std::get_if<Ready>(state) : nullptr;
    const auto* const arrival =
        ready != nullptr ? std::get_if<FetchedArrival>(&ready->arrival)
                         : nullptr;
    return arrival != nullptr and saved_in(*arrival) != nullptr
               ? std::optional{arrival->fetched}
               : std::nullopt;
  });
  return fetched.empty()
             ? QString{}
             : compare_words::saved(std::ranges::min(fetched), QLocale{},
                                    display_->time_zone(), clock_->now());
}

bool ComparePanel::allLoaded() const {
  return answered() == rows_.size() and refreshing() == 0 and
         not_refreshed() == 0;
}

bool ComparePanel::hasChart() const {
  return not feed_->chart()->content().series().empty();
}

QString ComparePanel::noChartText() const {
  if (rows_.empty() or hasChart()) {
    return {};
  }
  // A station that has its line without the chart showing one waits for the
  // others' units (CompareChartFeed).
  return compare_words::no_chart(count_of({RowKind::Loading, RowKind::Drawn}) >
                                 0);
}

}  // namespace mov::app
