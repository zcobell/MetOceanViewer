// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Data tab's network tree as a list model
// (mov/app/network_tree_list_model.hpp; decision 113), over made-up
// networks in three countries and International: the rows and their roles,
// opening and closing as row inserts and removes, the filter and the open
// state it gives back, Collapse all, the switches and the counts.

#include <QAbstractItemModel>
#include <QList>
#include <QMetaObject>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/app/network_tree_list_model.hpp"
#include "mov/app/search_fold.hpp"
#include "mov/test/must.hpp"
#include "mov/view/country.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/network_tree.hpp"

namespace {

using mov::app::NetworkTreeListModel;
using mov::app::TreeCounts;
namespace view = mov::view;

std::string fold(std::string_view text) {
  return mov::app::fold_for_search(
      QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())));
}

/// Type numbers: CO-OPS 0-1, CHS 2-3, Hub'Eau 4, UHSLC 5, NDBC 6-7.
view::NetworkList networks() {
  using view::TreeType;
  return {
      {.token = "noaa_coops",
       .name = "NOAA CO-OPS",
       .country = view::united_states,
       .display_rank = 0,
       .types = {TreeType{.token = "water_level", .label = "Water level"},
                 TreeType{.token = "predictions",
                          .label = "Tide predictions"}}},
      {.token = "chs",
       .name = "CHS IWLS",
       .country = mov::test::must(view::CountryCode::make("CA")),
       .display_rank = 0,
       .types = {TreeType{.token = "chs_gauge", .label = "Tide gauges"},
                 TreeType{.token = "chs_predictions",
                          .label = "Tide predictions"}}},
      {.token = "hubeau",
       .name = "Hub'Eau Hydrométrie",
       .country = mov::test::must(view::CountryCode::make("FR")),
       .display_rank = 0,
       .types = {TreeType{.token = "hubeau_level", .label = "Water level"}}},
      {.token = "uhslc",
       .name = "UHSLC",
       .country = view::International{},
       .display_rank = 0,
       .types = {TreeType{.token = "uhslc_gauge", .label = "Tide gauges"}}},
      {.token = "ndbc",
       .name = "NDBC",
       .country = view::united_states,
       .display_rank = 1,
       .types = {TreeType{.token = "buoy", .label = "Buoys"},
                 TreeType{.token = "fixed", .label = "Fixed stations"}}},
  };
}

/// A model and its owner: the shown types the model asks for are applied
/// at once, as StationLayers does, and the groups it asks to remember are
/// kept.
struct Rig {
  Rig()
      : tree{networks(), view::united_states, fold},
        shown{tree.start_shown(
            view::ShownTypes{std::vector<bool>(tree.type_count(), true)})},
        model{tree, shown, fold, [this](view::ShownTypes next) {
                shown = std::move(next);
                ++edits;
                model.update(shown, counts);
              }} {
    model.set_groups_editor([this](const view::GroupStates& groups) {
      remembered.push_back(groups);
    });
  }

  /// Each row as "<depth spaces><label>" and " ▾"/" ▸" for a group.
  [[nodiscard]] QStringList outline() const {
    QStringList out;
    for (int i = 0; i < model.rowCount(QModelIndex{}); ++i) {
      QString line =
          QString(2 * at(i, NetworkTreeListModel::DepthRole).toInt(), u' ') +
          at(i, NetworkTreeListModel::LabelRole).toString();
      if (at(i, NetworkTreeListModel::ExpandableRole).toBool()) {
        line += at(i, NetworkTreeListModel::ExpandedRole).toBool()
                    ? QStringLiteral(" ▾")
                    : QStringLiteral(" ▸");
      }
      out.push_back(line);
    }
    return out;
  }
  [[nodiscard]] QVariant at(int row, int role) const {
    return model.data(model.index(row), role);
  }
  /// The row labelled `label`, the first.
  [[nodiscard]] int row(const QString& label) const {
    for (int i = 0; i < model.rowCount(QModelIndex{}); ++i) {
      if (at(i, NetworkTreeListModel::LabelRole) == label) {
        return i;
      }
    }
    FAIL("no row " << label.toStdString());
    return -1;
  }

  view::NetworkTree tree;
  view::ShownTypes shown;
  TreeCounts counts;
  int edits = 0;
  std::vector<view::GroupStates> remembered;
  NetworkTreeListModel model;
};

/// The rows a model inserted and removed, as "+first-last" and
/// "-first-last", and whether it was ever reset.
struct RowLog {
  explicit RowLog(const QAbstractItemModel& model) {
    QObject::connect(
        &model, &QAbstractItemModel::rowsInserted, &model,
        [this](const QModelIndex&, int first, int last) {
          events.push_back(QStringLiteral("+%1-%2").arg(first).arg(last));
        });
    QObject::connect(
        &model, &QAbstractItemModel::rowsRemoved, &model,
        [this](const QModelIndex&, int first, int last) {
          events.push_back(QStringLiteral("-%1-%2").arg(first).arg(last));
        });
    QObject::connect(&model, &QAbstractItemModel::modelReset, &model,
                     [this] { reset = true; });
  }
  QStringList events;
  bool reset = false;
};

const QStringList at_first{QStringLiteral("United States ▾"),
                           QStringLiteral("  NOAA CO-OPS ▾"),
                           QStringLiteral("    Water level"),
                           QStringLiteral("    Tide predictions"),
                           QStringLiteral("  NDBC ▾"),
                           QStringLiteral("    Buoys"),
                           QStringLiteral("    Fixed stations"),
                           QStringLiteral("Canada ▸"),
                           QStringLiteral("France ▸"),
                           QStringLiteral("International ▸")};

}  // namespace

TEST_CASE("the tree's rows and their roles", "[app][network_tree]") {
  const Rig rig;
  CHECK(rig.model.countryLevel());
  CHECK(rig.model.networkCount() == 5);
  CHECK(rig.outline() == at_first);
  using M = NetworkTreeListModel;
  const int us = 0;
  CHECK(rig.at(us, M::KindRole) == "country");
  CHECK(rig.at(us, M::BadgeRole) == "US");
  CHECK(rig.at(us, M::ProviderRole) == QString{});
  CHECK(rig.at(us, M::CaptionRole) == "2 networks · 2 on");
  CHECK(rig.at(us, M::ShownRole) == true);
  const int canada = rig.row(QStringLiteral("Canada"));
  CHECK(rig.at(canada, M::CaptionRole) == "Off · CHS IWLS");
  CHECK(rig.at(canada, M::ShownRole) == false);
  CHECK(rig.at(canada, M::PartlyShownRole) == false);
  CHECK(rig.at(rig.row(QStringLiteral("International")), M::BadgeRole) ==
        QString{});
  const int coops = rig.row(QStringLiteral("NOAA CO-OPS"));
  CHECK(rig.at(coops, M::KindRole) == "network");
  CHECK(rig.at(coops, M::ProviderRole) == "noaa_coops");
  CHECK(rig.at(coops, M::DepthRole) == 1);
  const int buoys = rig.row(QStringLiteral("Buoys"));
  CHECK(rig.at(buoys, M::KindRole) == "type");
  CHECK(rig.at(buoys, M::ProviderRole) == "ndbc");
  CHECK(rig.at(buoys, M::TypeRole) == "buoy");
  CHECK(rig.at(buoys, M::DepthRole) == 2);
  CHECK(rig.at(buoys, M::MatchesRole) == false);
  CHECK(rig.at(buoys, M::MatchLengthRole) == 0);
  CHECK_FALSE(rig.at(99, M::LabelRole).isValid());
  CHECK_FALSE(rig.at(0, Qt::DisplayRole).isValid());
  CHECK(rig.model.rowCount(rig.model.index(0)) == 0);
  CHECK(rig.model.roleNames().value(M::MatchStartRole) == "matchStart");
}

TEST_CASE("opening and closing inserts and removes rows, never resets",
          "[app][network_tree]") {
  Rig rig;
  const RowLog log{rig.model};

  rig.model.setExpanded(rig.row(QStringLiteral("NOAA CO-OPS")), false);
  CHECK(log.events == QStringList{QStringLiteral("-2-3")});
  CHECK(rig.at(1, NetworkTreeListModel::CaptionRole) == QString{});
  CHECK(rig.remembered.back() ==
        view::GroupStates{{"network:noaa_coops", false}});

  rig.model.setExpanded(rig.row(QStringLiteral("Canada")), true);
  CHECK(log.events.back() == QStringLiteral("+6-8"));
  CHECK(rig.outline().mid(5, 4) ==
        QStringList{QStringLiteral("Canada ▾"), QStringLiteral("  CHS IWLS ▾"),
                    QStringLiteral("    Tide gauges"),
                    QStringLiteral("    Tide predictions")});
  CHECK_FALSE(log.reset);

  SECTION("a type row is no group") {
    const std::size_t before = rig.remembered.size();
    rig.model.setExpanded(rig.row(QStringLiteral("Buoys")), false);
    rig.model.setExpanded(-1, true);
    rig.model.setExpanded(99, true);
    CHECK(rig.remembered.size() == before);
  }

  SECTION("Collapse all, then * on a country") {
    rig.model.collapseAll();
    CHECK(rig.outline() == QStringList{QStringLiteral("United States ▸"),
                                       QStringLiteral("Canada ▸"),
                                       QStringLiteral("France ▸"),
                                       QStringLiteral("International ▸")});
    // Every country opens; their networks stay closed.
    rig.model.expandSiblings(rig.row(QStringLiteral("France")));
    CHECK(rig.model.rowCount(QModelIndex{}) == 4 + 2 + 1 + 1 + 1);
    rig.model.expandSiblings(-1);
    CHECK_FALSE(log.reset);
  }

  SECTION("the remembered groups come back, from the settings") {
    rig.model.set_saved_groups({{"country:US", false}});
    CHECK(rig.outline() == QStringList{QStringLiteral("United States ▸"),
                                       QStringLiteral("Canada ▸"),
                                       QStringLiteral("France ▸"),
                                       QStringLiteral("International ▸")});
    CHECK(rig.model.saved_groups() == view::GroupStates{{"country:US", false}});
  }
}

TEST_CASE("the filter opens its matches and gives the open state back",
          "[app][network_tree]") {
  Rig rig;
  const RowLog log{rig.model};
  int filter_changes = 0;
  QObject::connect(&rig.model, &NetworkTreeListModel::filterChanged, &rig.model,
                   [&] { ++filter_changes; });
  rig.model.setExpanded(rig.row(QStringLiteral("NDBC")), false);
  const std::size_t remembered = rig.remembered.size();

  rig.model.setFilter(QStringLiteral(" Tide "));
  CHECK(filter_changes == 1);
  CHECK(rig.model.filter() == QStringLiteral(" Tide "));
  CHECK(rig.model.filterCaption() ==
        QStringLiteral("4 types match in 3 networks"));
  CHECK_FALSE(rig.model.nothingMatches());
  CHECK(rig.outline() ==
        QStringList{
            QStringLiteral("United States ▾"),
            QStringLiteral("  NOAA CO-OPS ▾"),
            QStringLiteral("    Tide predictions"), QStringLiteral("Canada ▾"),
            QStringLiteral("  CHS IWLS ▾"), QStringLiteral("    Tide gauges"),
            QStringLiteral("    Tide predictions"),
            QStringLiteral("International ▾"), QStringLiteral("  UHSLC ▾"),
            QStringLiteral("    Tide gauges")});
  const int predictions = 2;
  CHECK(rig.at(predictions, NetworkTreeListModel::MatchesRole) == true);
  CHECK(rig.at(predictions, NetworkTreeListModel::MatchStartRole) == 0);
  CHECK(rig.at(predictions, NetworkTreeListModel::MatchLengthRole) == 4);
  CHECK_FALSE(log.reset);

  SECTION("closing a group while filtering is not remembered") {
    rig.model.setExpanded(rig.row(QStringLiteral("CHS IWLS")), false);
    CHECK(rig.model.rowCount(QModelIndex{}) == 8);
    CHECK(rig.remembered.size() == remembered);
  }

  SECTION("a match after folding has no mark") {
    rig.model.setFilter(QStringLiteral("hydrometrie"));
    const int hubeau = rig.row(QString::fromUtf8("Hub'Eau Hydrométrie"));
    CHECK(rig.at(hubeau, NetworkTreeListModel::MatchesRole) == true);
    CHECK(rig.at(hubeau, NetworkTreeListModel::MatchLengthRole) == 0);
    rig.model.setFilter(QStringLiteral("eau"));
    CHECK(rig.at(rig.row(QString::fromUtf8("Hub'Eau Hydrométrie")),
                 NetworkTreeListModel::MatchStartRole) == 4);
  }

  SECTION("the mark follows the text, the rows staying") {
    rig.model.setFilter(QStringLiteral("Tid"));
    std::vector<int> marked;
    const QMetaObject::Connection watch = QObject::connect(
        &rig.model, &QAbstractItemModel::dataChanged, &rig.model,
        [&marked](const QModelIndex& first, const QModelIndex& last,
                  const QList<int>& roles) {
          if (roles.contains(NetworkTreeListModel::MatchLengthRole)) {
            for (int i = first.row(); i <= last.row(); ++i) {
              marked.push_back(i);
            }
          }
        });
    rig.model.setFilter(QStringLiteral("Tide"));
    CHECK(rig.at(predictions, NetworkTreeListModel::MatchLengthRole) == 4);
    CHECK(std::ranges::find(marked, predictions) != marked.end());
    // `marked` goes with the section; the rest of the case filters again.
    QObject::disconnect(watch);
  }

  SECTION("nothing matches") {
    rig.model.setFilter(QStringLiteral("xyz"));
    CHECK(rig.model.rowCount(QModelIndex{}) == 0);
    CHECK(rig.model.nothingMatches());
    CHECK(rig.model.filterCaption() ==
          QString::fromUtf8("No country, network or type matches “xyz”"));
  }

  // Cleared: the open state from before, NDBC closed and Canada too.
  rig.model.setFilter(QString{});
  CHECK(rig.model.filterCaption().isEmpty());
  CHECK_FALSE(rig.model.nothingMatches());
  CHECK(rig.outline() == QStringList{QStringLiteral("United States ▾"),
                                     QStringLiteral("  NOAA CO-OPS ▾"),
                                     QStringLiteral("    Water level"),
                                     QStringLiteral("    Tide predictions"),
                                     QStringLiteral("  NDBC ▸"),
                                     QStringLiteral("Canada ▸"),
                                     QStringLiteral("France ▸"),
                                     QStringLiteral("International ▸")});
  CHECK(rig.remembered.size() == remembered);
  // The same text again: nothing.
  const int changes = filter_changes;
  rig.model.setFilter(QString{});
  CHECK(filter_changes == changes);
}

TEST_CASE("a switch asks the owner; the rows follow its answer",
          "[app][network_tree]") {
  Rig rig;
  using M = NetworkTreeListModel;
  const int canada = rig.row(QStringLiteral("Canada"));
  rig.model.setShown(canada, true);
  CHECK(rig.edits == 1);
  CHECK(rig.shown.contains(2));
  CHECK(rig.shown.contains(3));
  CHECK(rig.at(canada, M::ShownRole) == true);
  CHECK(rig.at(canada, M::CaptionRole) == "CHS IWLS");
  rig.model.setShown(rig.row(QStringLiteral("Fixed stations")), false);
  rig.model.setExpanded(rig.row(QStringLiteral("NDBC")), false);
  const int ndbc = rig.row(QStringLiteral("NDBC"));
  CHECK(rig.at(ndbc, M::CaptionRole) == "Fixed stations off");
  CHECK(rig.at(ndbc, M::PartlyShownRole) == true);
  CHECK(rig.at(0, M::PartlyShownRole) == true);
  rig.model.setShown(-1, true);
  rig.model.setShown(99, true);
  CHECK(rig.edits == 2);
}

TEST_CASE("the counts: a type's, a network's, a country's sum",
          "[app][network_tree]") {
  Rig rig;
  using M = NetworkTreeListModel;
  CHECK(rig.at(0, M::CountKnownRole) == false);
  CHECK_FALSE(rig.at(0, M::InViewRole).isValid());
  rig.counts = TreeCounts{
      .by_type = {5, 1, std::nullopt, std::nullopt, std::nullopt, std::nullopt,
                  2, 0},
      .by_network = {5, std::nullopt, std::nullopt, std::nullopt, 2}};
  rig.model.update(rig.shown, rig.counts);
  CHECK(rig.at(0, M::InViewRole) == 7);
  CHECK(rig.at(rig.row(QStringLiteral("NOAA CO-OPS")), M::InViewRole) == 5);
  CHECK(rig.at(rig.row(QStringLiteral("Tide predictions")), M::InViewRole) ==
        1);
  CHECK(rig.at(rig.row(QStringLiteral("Fixed stations")), M::InViewRole) == 0);
  CHECK(rig.at(rig.row(QStringLiteral("Canada")), M::CountKnownRole) == false);
}
