// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/saved_answer.hpp"

#include <optional>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/view/coops_choice.hpp"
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
            return SavedUsgs{
                .station = c.station,
                .series = c.series ? c.series->chosen_series() : c.wish};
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
            return UsgsChoice{
                .station = s.station, .series = std::nullopt, .wish = s.series};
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

bool same_question(const Question& a, const Question& b) {
  return a.range == b.range and same_choice(a.choice, b.choice);
}

}  // namespace mov::view
