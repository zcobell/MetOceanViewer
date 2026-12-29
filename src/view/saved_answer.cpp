// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/saved_answer.hpp"

#include <expected>
#include <optional>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/usgs_series_menu.hpp"

namespace mov::view {

namespace {

[[nodiscard]] bool same_wish(const CoopsWish& a, const CoopsWish& b) {
  return a.product == b.product and
         (a.datum == b.datum or not core::coops::takes_datum(a.product));
}

}  // namespace

SavedChoice saved_choice(const MemberChoice& choice) {
  return std::visit(
      core::Overloaded{
          [](const CoopsChoice& c) -> SavedChoice {
            return SavedCoops{.station = c.station(), .wish = c.wish()};
          },
          [](const CoopsUnlisted& c) -> SavedChoice {
            return SavedCoops{.station = c.station, .wish = c.wish};
          },
          [](const UsgsChoice& c) -> SavedChoice {
            return SavedUsgs{.station = c.station,
                             .series = std::visit(
                                 core::Overloaded{[](const UsgsPending& p) {
                                                    return p.wish;
                                                  },
                                                  [](const UsgsSeriesMenu& m) {
                                                    return m.chosen_series();
                                                  }},
                                 c.series)};
          },
          [](const NdbcChoice& c) -> SavedChoice { return c; },
          [](const ProjectStation& c) -> SavedChoice { return c; }},
      choice);
}

MemberChoice from_saved(const SavedChoice& saved) {
  return std::visit(
      core::Overloaded{
          [](const SavedCoops& s) -> MemberChoice {
            return CoopsUnlisted{.station = s.station,
                                 .reason = UnlistedReason::no_catalog,
                                 .wish = s.wish};
          },
          [](const SavedUsgs& s) -> MemberChoice {
            return UsgsChoice{.station = s.station,
                              .series = UsgsPending{.wish = s.series}};
          },
          [](const NdbcChoice& s) -> MemberChoice { return s; },
          [](const ProjectStation& s) -> MemberChoice { return s; }},
      saved);
}

bool same_choice(const SavedChoice& a, const SavedChoice& b) {
  return std::visit(
      core::Overloaded{
          [](const SavedCoops& x, const SavedCoops& y) {
            return x.station == y.station and
                   x.wish.has_value() == y.wish.has_value() and
                   (not x.wish or same_wish(*x.wish, *y.wish));
          },
          [](const SavedUsgs& x, const SavedUsgs& y) { return x == y; },
          [](const NdbcChoice& x, const NdbcChoice& y) {
            return x.station == y.station;
          },
          [](const ProjectStation& x, const ProjectStation& y) {
            return x == y;
          },
          [](const auto&, const auto&) { return false; }},
      a, b);
}

std::optional<Question> question_of(const RequestState& request) {
  return as_member(request.station)
      .transform([&request](const MemberChoice& station) {
        return Question{.range = request.range,
                        .choice = saved_choice(station)};
      });
}

SavedChoice saved_choice(const AnsweredChoice& answered) {
  return std::visit(
      core::Overloaded{
          [](const CoopsAnswer& c) -> SavedChoice {
            return SavedCoops{.station = c.station, .wish = c.wish};
          },
          [](const UsgsAnswer& c) -> SavedChoice {
            return SavedUsgs{.station = c.station, .series = c.series};
          },
          [](const NdbcChoice& c) -> SavedChoice { return c; }},
      answered);
}

std::optional<AnsweredChoice> answered_choice(const StationChoice& station) {
  using Out = std::optional<AnsweredChoice>;
  return std::visit(
      core::Overloaded{
          [](const CoopsChoice& c) -> Out {
            return CoopsAnswer{.station = c.station(), .wish = c.wish()};
          },
          [](const CoopsUnlisted& c) -> Out {
            return c.wish.transform([&c](const CoopsWish& wish) {
              return AnsweredChoice{
                  CoopsAnswer{.station = c.station, .wish = wish}};
            });
          },
          [](const UsgsChoice& c) -> Out {
            const auto* const menu = std::get_if<UsgsSeriesMenu>(&c.series);
            const auto chosen =
                menu != nullptr ? menu->chosen_series() : std::nullopt;
            return chosen ? Out{UsgsAnswer{.station = c.station,
                                           .series = *chosen,
                                           .site = menu->site()}}
                          : std::nullopt;
          },
          [](const NdbcChoice& c) -> Out { return c; },
          [](const NoStation&) -> Out { return std::nullopt; },
          [](const ProjectStation&) -> Out { return std::nullopt; }},
      station);
}

namespace {

/// Whether `at` can be what `range` was at some time.
[[nodiscard]] bool are_instants_of(const core::TimeRange& at,
                                   const core::QueryRange& range) {
  return std::visit(
      core::Overloaded{
          [&at](const core::Latest& latest) {
            return at.end() - at.begin() == latest.span.duration();
          },
          [&at](const core::Between& between) { return between.range == at; }},
      range);
}

}  // namespace

SavedAnswer::SavedAnswer(SavedAnswerParts parts)
    : parts_{std::move(parts)},
      asked_{.range = parts_.range, .choice = saved_choice(parts_.choice)} {}

std::expected<SavedAnswer, SavedAnswerError> SavedAnswer::make(
    SavedAnswerParts parts) {
  if (not are_instants_of(parts.at, parts.range)) {
    return std::unexpected{SavedAnswerError::other_instants};
  }
  return SavedAnswer{std::move(parts)};
}

Relisted<MemberChoice> choose_again(
    const SavedChoice& saved, const io::CoopsCatalog* coops,
    const std::optional<core::coops::Datum>& picked) {
  const MemberChoice choice = from_saved(saved);
  if (coops == nullptr) {
    return {.choice = choice, .gone = std::nullopt};
  }
  Relisted<MemberChoice> listed = relist_member(choice, *coops);
  auto* const gauge = std::get_if<CoopsChoice>(&listed.choice);
  const auto row =
      gauge != nullptr and picked
          ? row_of(gauge->datum_rows(), *picked, &CoopsDatumRow::datum)
          : std::nullopt;
  if (row) {
    gauge->choose_datum(*row);
    if (listed.gone and
        std::holds_alternative<core::coops::Datum>(*listed.gone)) {
      listed.gone.reset();  // it would not have been chosen
    }
  }
  return listed;
}

}  // namespace mov::view
