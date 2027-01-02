// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Data panel's network tree as a list model
// (mov/app/network_tree_list_model.hpp; decision 113), over made-up
// networks in three regions and International: the rows and their roles,
// opening and closing as row inserts and removes, the filter and the open
// state it gives back, Collapse all, the switches and the counts.

#include <QAbstractItemModel>
#include <QByteArray>
#include <QHash>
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

/// Five networks, in the list's order, which is not the rows'.
view::NetworkList networks() {
  using view::TreeType;
  return {
      {.token = "noaa_coops",
       .name = "NOAA CO-OPS",
       .country = view::united_states,
       .display_rank = 0,
       .types = {TreeType{.token = "noaa_coops.water_level",
                          .label = "Water level"},
                 TreeType{.token = "noaa_coops.predictions",
                          .label = "Tide predictions"}}},
      {.token = "qld_tides",
       .name = "Queensland tides",
       .country = mov::test::must(view::CountryCode::make("AU")),
       .display_rank = 0,
       .types = {TreeType{.token = "qld_tides.gauge", .label = "Gauges"},
                 TreeType{.token = "qld_tides.predictions",
                          .label = "Tide predictions"}}},
      {.token = "hubeau",
       .name = "Hub'Eau Hydrométrie",
       .country = mov::test::must(view::CountryCode::make("FR")),
       .display_rank = 0,
       .types = {TreeType{.token = "hubeau.level", .label = "Water level"}}},
      {.token = "uhslc",
       .name = "UHSLC",
       .country = view::International{},
       .display_rank = 0,
       .types = {TreeType{.token = "uhslc.gauge", .label = "Tide gauges"}}},
      {.token = "ndbc",
       .name = "NDBC",
       .country = view::united_states,
       .display_rank = 1,
       .types = {TreeType{.token = "ndbc.buoy", .label = "Buoys"},
                 TreeType{.token = "ndbc.fixed", .label = "Fixed stations"}}},
  };
}

/// A model and its owner: the shown types the model asks for are applied
/// at once, as StationLayers does, and the groups it asks to remember are
/// kept.
struct Rig {
  Rig()
      : tree{networks(), view::united_states, fold},
        defaults{std::vector<bool>(tree.type_count(), true)},
        shown{tree.start_shown(defaults)},
        model{tree, shown, defaults, [this](view::ShownTypes next) {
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
  [[nodiscard]] NetworkTreeListModel::RowKind kind(int row) const {
    return at(row, NetworkTreeListModel::KindRole)
        .value<NetworkTreeListModel::RowKind>();
  }
  /// The parts of the row's name the filter marks.
  [[nodiscard]] QStringList marked(int row) const {
    const auto marks =
        at(row, NetworkTreeListModel::MarksRole).value<QList<int>>();
    const QString label = at(row, NetworkTreeListModel::LabelRole).toString();
    QStringList out;
    for (qsizetype i = 0; i + 1 < marks.size(); i += 2) {
      out.push_back(label.mid(marks[i], marks[i + 1]));
    }
    return out;
  }
  [[nodiscard]] NetworkTreeListModel::Coverage coverage(int row) const {
    return at(row, NetworkTreeListModel::CoverageRole)
        .value<NetworkTreeListModel::Coverage>();
  }
  /// The type numbers under the node named `name`, the first.
  [[nodiscard]] std::vector<view::TypeNumber> types_of(
      std::string_view name) const {
    for (std::size_t i = 0; i < tree.size(); ++i) {
      if (tree.name(view::NodeIndex{i}) == name) {
        const auto types = tree.types_under(view::NodeIndex{i});
        return {types.begin(), types.end()};
      }
    }
    FAIL("no node " << name);
    return {};
  }
  /// Whether all the types under the node named `name` are shown.
  [[nodiscard]] bool shows(std::string_view name) const {
    return std::ranges::all_of(types_of(name), [this](view::TypeNumber t) {
      return shown.contains(t);
    });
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
  view::ShownTypes defaults;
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

/// A view's copy of the rows, kept only from the model's signals, as a
/// Repeater keeps its delegates: a signal with a wrong range, or a change
/// without one, makes it differ from the model.
struct Mirror {
  explicit Mirror(const QAbstractItemModel& source) : model{&source} {
    for (int i = 0; i < model->rowCount(); ++i) {
      rows.push_back(read(i));
    }
    QObject::connect(model, &QAbstractItemModel::rowsInserted, model,
                     [this](const QModelIndex&, int first, int last) {
                       REQUIRE(first >= 0);
                       REQUIRE(first <= rows.size());
                       for (int i = first; i <= last; ++i) {
                         rows.insert(i, read(i));
                       }
                       REQUIRE(rows.size() == model->rowCount());
                     });
    QObject::connect(model, &QAbstractItemModel::rowsRemoved, model,
                     [this](const QModelIndex&, int first, int last) {
                       REQUIRE(first >= 0);
                       REQUIRE(last < rows.size());
                       rows.remove(first, last - first + 1);
                       REQUIRE(rows.size() == model->rowCount());
                     });
    QObject::connect(model, &QAbstractItemModel::dataChanged, model,
                     [this](const QModelIndex& first, const QModelIndex& last,
                            const QList<int>& roles) {
                       for (int i = first.row(); i <= last.row(); ++i) {
                         for (const int role : roles) {
                           rows[i].insert(role, model->index(i, 0).data(role));
                         }
                       }
                     });
  }

  /// Every role of row `i`, from the model.
  [[nodiscard]] QHash<int, QVariant> read(int i) const {
    QHash<int, QVariant> out;
    const QHash<int, QByteArray> names = model->roleNames();
    for (auto role = names.keyBegin(); role != names.keyEnd(); ++role) {
      out.insert(*role, model->index(i, 0).data(*role));
    }
    return out;
  }
  /// Whether the copy is the model's rows, every role.
  [[nodiscard]] bool faithful() const {
    if (rows.size() != model->rowCount()) {
      return false;
    }
    for (int i = 0; i < model->rowCount(); ++i) {
      if (rows[i] != read(i)) {
        return false;
      }
    }
    return true;
  }

  const QAbstractItemModel* model;
  QList<QHash<int, QVariant>> rows;
};

const QStringList at_first{QStringLiteral("North America ▾"),
                           QStringLiteral("  NOAA CO-OPS ▾"),
                           QStringLiteral("    Water level"),
                           QStringLiteral("    Tide predictions"),
                           QStringLiteral("  NDBC ▾"),
                           QStringLiteral("    Buoys"),
                           QStringLiteral("    Fixed stations"),
                           QStringLiteral("Australia and New Zealand ▸"),
                           QStringLiteral("Europe ▸"),
                           QStringLiteral("International ▸")};

}  // namespace

TEST_CASE("the tree's rows and their roles", "[app][network_tree]") {
  const Rig rig;
  CHECK(rig.model.regionLevel());
  CHECK(rig.model.networkCount() == 5);
  CHECK(rig.outline() == at_first);
  using M = NetworkTreeListModel;
  const int us = rig.row(QStringLiteral("North America"));
  CHECK(us == 0);
  CHECK(rig.kind(us) == M::RowKind::Region);
  CHECK(rig.at(us, M::CountryRole) == QString{});
  CHECK(rig.at(us, M::ProviderRole) == QString{});
  CHECK(rig.at(us, M::CaptionRole) == "2 networks · 2 on");
  CHECK(rig.at(us, M::SpokenRole) == "shown, 2 networks");
  CHECK(rig.coverage(us) == M::Coverage::Shown);
  const int australia = rig.row(QStringLiteral("Australia and New Zealand"));
  CHECK(rig.at(australia, M::CaptionRole) == "Off · Australia");
  CHECK(rig.at(australia, M::SpokenRole) == "hidden, Australia");
  CHECK(rig.coverage(australia) == M::Coverage::Hidden);
  const int coops = rig.row(QStringLiteral("NOAA CO-OPS"));
  CHECK(rig.kind(coops) == M::RowKind::Network);
  CHECK(rig.at(coops, M::ProviderRole) == "noaa_coops");
  CHECK(rig.at(coops, M::DepthRole) == 1);
  CHECK(rig.at(coops, M::CountryRole) == "United States");
  const int buoys = rig.row(QStringLiteral("Buoys"));
  CHECK(rig.kind(buoys) == M::RowKind::Type);
  CHECK(rig.at(buoys, M::ProviderRole) == "ndbc");
  CHECK(rig.at(buoys, M::TypeRole) == "ndbc.buoy");
  CHECK(rig.at(buoys, M::DepthRole) == 2);
  CHECK(rig.marked(buoys).isEmpty());
  CHECK_FALSE(rig.at(99, M::LabelRole).isValid());
  CHECK_FALSE(rig.at(0, Qt::DisplayRole).isValid());
  CHECK(rig.model.rowCount(rig.model.index(0)) == 0);
  CHECK(rig.model.roleNames().value(M::MarksRole) == "marks");
  CHECK(rig.model.roleNames().value(M::CountryRole) == "country");
  CHECK(rig.model.roleNames().value(M::CoverageRole) == "coverage");
  CHECK(rig.model.roleNames().value(M::SpokenRole) == "spoken");
  CHECK(rig.model.roleNames().value(M::CountryMarksRole) == "countryMarks");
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

  rig.model.setExpanded(rig.row(QStringLiteral("Australia and New Zealand")),
                        true);
  CHECK(log.events.back() == QStringLiteral("+6-8"));
  CHECK(rig.outline().mid(5, 4) ==
        QStringList{QStringLiteral("Australia and New Zealand ▾"),
                    QStringLiteral("  Queensland tides ▾"),
                    QStringLiteral("    Gauges"),
                    QStringLiteral("    Tide predictions")});
  CHECK_FALSE(log.reset);

  SECTION("a type row is no group") {
    const std::size_t before = rig.remembered.size();
    rig.model.setExpanded(rig.row(QStringLiteral("Buoys")), false);
    rig.model.setExpanded(-1, true);
    rig.model.setExpanded(99, true);
    CHECK(rig.remembered.size() == before);
  }

  SECTION("Collapse all, then * on a region") {
    rig.model.collapseAll();
    CHECK(rig.outline() ==
          QStringList{QStringLiteral("North America ▸"),
                      QStringLiteral("Australia and New Zealand ▸"),
                      QStringLiteral("Europe ▸"),
                      QStringLiteral("International ▸")});
    // Every region opens; their networks stay closed.
    rig.model.expandSiblings(rig.row(QStringLiteral("Europe")));
    CHECK(rig.model.rowCount(QModelIndex{}) == 4 + 2 + 1 + 1 + 1);
    rig.model.expandSiblings(-1);
    CHECK_FALSE(log.reset);
  }

  SECTION("the remembered groups come back, from the settings") {
    rig.model.set_saved_groups({{"region:north_america", false}});
    CHECK(rig.outline() ==
          QStringList{QStringLiteral("North America ▸"),
                      QStringLiteral("Australia and New Zealand ▸"),
                      QStringLiteral("Europe ▸"),
                      QStringLiteral("International ▸")});
    CHECK(rig.model.saved_groups() ==
          view::GroupStates{{"region:north_america", false}});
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
        QStringLiteral("1 network and 3 types match"));
  CHECK_FALSE(rig.model.nothingMatches());
  CHECK(
      rig.outline() ==
      QStringList{
          QStringLiteral("North America ▾"), QStringLiteral("  NOAA CO-OPS ▾"),
          QStringLiteral("    Tide predictions"),
          QStringLiteral("Australia and New Zealand ▾"),
          QStringLiteral("  Queensland tides ▾"), QStringLiteral("    Gauges"),
          QStringLiteral("    Tide predictions"),
          QStringLiteral("International ▾"), QStringLiteral("  UHSLC ▾"),
          QStringLiteral("    Tide gauges")});
  const int predictions = 2;
  CHECK(rig.model.filtering());
  CHECK(rig.model.firstMatch() == predictions);
  CHECK(rig.marked(predictions) == QStringList{QStringLiteral("Tide")});
  CHECK_FALSE(log.reset);

  SECTION("closing a group while filtering is not remembered") {
    rig.model.setExpanded(rig.row(QStringLiteral("Queensland tides")), false);
    CHECK(rig.model.rowCount(QModelIndex{}) == 8);
    CHECK(rig.remembered.size() == remembered);
  }

  SECTION("a match after folding is marked as it is written") {
    rig.model.setFilter(QStringLiteral("hydrometrie HUB"));
    const int hubeau = rig.row(QString::fromUtf8("Hub'Eau Hydrométrie"));
    CHECK(rig.model.firstMatch() == hubeau);
    CHECK(rig.marked(hubeau) ==
          QStringList{QStringLiteral("Hub"), QString::fromUtf8("Hydrométrie")});
    rig.model.setFilter(QStringLiteral("met"));
    CHECK(rig.marked(rig.row(QString::fromUtf8("Hub'Eau Hydrométrie"))) ==
          QStringList{QString::fromUtf8("mét")});
  }

  SECTION("a country finds its network, and is marked in its row") {
    rig.model.setFilter(QStringLiteral("FRANCE"));
    const int hubeau = rig.row(QString::fromUtf8("Hub'Eau Hydrométrie"));
    CHECK(rig.model.firstMatch() == hubeau);
    CHECK(rig.at(hubeau, NetworkTreeListModel::CountryRole) == "France");
    CHECK(rig.marked(hubeau).isEmpty());
    CHECK(rig.at(hubeau, NetworkTreeListModel::CountryMarksRole)
              .value<QList<int>>() == QList<int>{0, 6});
    CHECK(rig.model.filterCaption() == QStringLiteral("1 network matches"));
  }

  SECTION("only spaces, of any kind, are no filter") {
    for (const char* const typed : {"  ", "\u00a0"}) {
      rig.model.setFilter(QString::fromUtf8(typed));
      CHECK_FALSE(rig.model.filtering());
      CHECK_FALSE(rig.model.nothingMatches());
      CHECK(rig.model.filterCaption().isEmpty());
      CHECK(rig.model.firstMatch() == -1);
    }
  }

  SECTION("the mark follows the text, the rows staying") {
    rig.model.setFilter(QStringLiteral("Tid"));
    std::vector<int> marked;
    const QMetaObject::Connection watch = QObject::connect(
        &rig.model, &QAbstractItemModel::dataChanged, &rig.model,
        [&marked](const QModelIndex& first, const QModelIndex& last,
                  const QList<int>& roles) {
          if (roles.contains(NetworkTreeListModel::MarksRole)) {
            for (int i = first.row(); i <= last.row(); ++i) {
              marked.push_back(i);
            }
          }
        });
    rig.model.setFilter(QStringLiteral("Tide"));
    CHECK(rig.marked(predictions) == QStringList{QStringLiteral("Tide")});
    CHECK(std::ranges::find(marked, predictions) != marked.end());
    // `marked` goes with the section; the rest of the case filters again.
    QObject::disconnect(watch);
  }

  SECTION("nothing matches") {
    rig.model.setFilter(QStringLiteral("xyz"));
    CHECK(rig.model.rowCount(QModelIndex{}) == 0);
    CHECK(rig.model.nothingMatches());
    CHECK(
        rig.model.filterCaption() ==
        QString::fromUtf8("No region, country, network or type matches “xyz”"));
  }

  // Cleared: the open state from before, NDBC closed and the other regions
  // too.
  rig.model.setFilter(QString{});
  CHECK(rig.model.filterCaption().isEmpty());
  CHECK_FALSE(rig.model.nothingMatches());
  CHECK(rig.outline() ==
        QStringList{
            QStringLiteral("North America ▾"),
            QStringLiteral("  NOAA CO-OPS ▾"),
            QStringLiteral("    Water level"),
            QStringLiteral("    Tide predictions"), QStringLiteral("  NDBC ▸"),
            QStringLiteral("Australia and New Zealand ▸"),
            QStringLiteral("Europe ▸"), QStringLiteral("International ▸")});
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
  const int australia = rig.row(QStringLiteral("Australia and New Zealand"));
  rig.model.clickEye(australia);
  CHECK(rig.edits == 1);
  CHECK(rig.shows("Queensland tides"));
  CHECK_FALSE(rig.shows("UHSLC"));
  CHECK(rig.coverage(australia) == M::Coverage::Shown);
  CHECK(rig.at(australia, M::CaptionRole) == "Queensland tides");
  rig.model.clickEye(rig.row(QStringLiteral("Fixed stations")));
  rig.model.setExpanded(rig.row(QStringLiteral("NDBC")), false);
  const int ndbc = rig.row(QStringLiteral("NDBC"));
  CHECK(rig.at(ndbc, M::CaptionRole) == "Fixed stations off");
  CHECK(rig.at(ndbc, M::SpokenRole) ==
        "some types shown, Fixed stations hidden");
  CHECK(rig.coverage(ndbc) == M::Coverage::PartlyShown);
  CHECK(rig.coverage(rig.row(QStringLiteral("North America"))) ==
        M::Coverage::PartlyShown);
  rig.model.clickEye(-1);
  rig.model.clickEye(99);
  CHECK(rig.edits == 2);

  SECTION("hidden by its eye and shown again: what the user chose") {
    rig.model.clickEye(ndbc);
    CHECK(rig.coverage(ndbc) == M::Coverage::Hidden);
    rig.model.clickEye(ndbc);
    CHECK(rig.shows("Buoys"));
    CHECK_FALSE(rig.shows("Fixed stations"));
  }

  SECTION("hidden by its owner, a session: the same") {
    rig.model.update(view::ShownTypes{}, rig.counts);
    rig.model.clickEye(rig.row(QStringLiteral("North America")));
    CHECK(rig.shows("NOAA CO-OPS"));
    CHECK(rig.shows("Buoys"));
    CHECK_FALSE(rig.shows("Fixed stations"));
  }
}

TEST_CASE("the counts: a type's, a network's, a region's sum",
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
  CHECK(rig.at(rig.row(QStringLiteral("Australia and New Zealand")),
               M::CountKnownRole) == false);
}

TEST_CASE("a view that follows the signals has the model's rows",
          "[app][network_tree]") {
  Rig rig;
  const Mirror mirror{rig.model};
  const RowLog log{rig.model};
  const auto filtered = [&](const char* typed) {
    INFO("filter " << typed);
    rig.model.setFilter(QString::fromUtf8(typed));
    CHECK(mirror.faithful());
  };
  filtered("tide");
  filtered("water noaa");
  filtered("fixed");
  filtered("tide");
  filtered("xyz");
  filtered("gauges");
  filtered("");
  rig.model.collapseAll();
  CHECK(mirror.faithful());
  rig.model.expandSiblings(
      rig.row(QStringLiteral("Australia and New Zealand")));
  CHECK(mirror.faithful());
  rig.model.clickEye(rig.row(QStringLiteral("Australia and New Zealand")));
  CHECK(mirror.faithful());
  rig.counts.by_type = {1, 2, 3, 4, 5, 6, 7, 8};
  rig.counts.by_network = {3, 7, 5, 6, 15};
  rig.model.update(rig.shown, rig.counts);
  CHECK(mirror.faithful());
  rig.model.set_saved_groups({});
  CHECK(mirror.faithful());
  CHECK(rig.outline() == at_first);
  CHECK_FALSE(log.reset);
}

TEST_CASE("a row's parent row", "[app][network_tree]") {
  const Rig rig;
  const int coops = rig.row(QStringLiteral("NOAA CO-OPS"));
  const int home = rig.row(QStringLiteral("North America"));
  CHECK(rig.model.parentRow(rig.row(QStringLiteral("Tide predictions"))) ==
        coops);
  CHECK(rig.model.parentRow(coops) == home);
  CHECK(rig.model.parentRow(home) == -1);
  CHECK(rig.model.parentRow(
            rig.row(QStringLiteral("Australia and New Zealand"))) == -1);
  CHECK(rig.model.parentRow(-1) == -1);
  CHECK(rig.model.parentRow(99) == -1);
  CHECK(rig.model.firstMatch() == -1);
}
