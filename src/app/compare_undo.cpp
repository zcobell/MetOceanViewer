// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_undo.hpp"

#include <QObject>
#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>

#include "mov/app/choice_catalog.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::app {

namespace {

[[nodiscard]] std::size_t count_of(const KeptMembers& members) {
  return static_cast<std::size_t>(std::ranges::count_if(
      members, [](const auto& member) { return member.has_value(); }));
}

}  // namespace

// ---- What was cleared ----

ClearedCompare::ClearedCompare(KeptMembers members,
                               std::optional<core::QueryRange> asked,
                               std::size_t taken_out)
    : members_{std::move(members)}, asked_{asked}, taken_out_{taken_out} {}

std::optional<ClearedCompare> ClearedCompare::make(
    KeptMembers taken, std::optional<core::QueryRange> asked) {
  const std::size_t stations = count_of(taken);
  if (stations == 0) {
    return std::nullopt;
  }
  return ClearedCompare{std::move(taken), asked, stations};
}

std::size_t ClearedCompare::left() const noexcept { return count_of(members_); }

std::optional<ClearedCompare> ClearedCompare::without(
    view::LayerId layer) const {
  ClearedCompare rest = *this;
  std::ranges::replace_if(
      rest.members_,
      [layer](const std::optional<KeptMember>& member) {
        return member and is_of_layer(member->choice, layer);
      },
      std::nullopt);
  return rest.left() > 0 ? std::optional{std::move(rest)} : std::nullopt;
}

ClearedCompare ClearedCompare::relisted(const io::CoopsCatalog& catalog) const {
  ClearedCompare listed = *this;
  std::ranges::transform(
      members_, listed.members_.begin(),
      [&catalog](const std::optional<KeptMember>& member) {
        return member.transform([&catalog](const KeptMember& was) {
          return mov::app::relisted(was, &catalog);
        });
      });
  return listed;
}

// ---- The offer ----

CompareUndo::CompareUndo(CompareSet& set, CompareData& data,
                         StationSources stations, QObject* parent)
    : QObject{parent}, set_{&set}, data_{&data} {
  QObject::connect(set_, &CompareSet::added, this,
                   [this] { set_offer(std::nullopt); });
  QObject::connect(&stations.projects, &ProjectLayerListModel::removed, this,
                   [this](view::LayerId layer) {
                     if (offer_) {
                       set_offer(offer_->without(layer));
                     }
                   });
  QObject::connect(&stations.projects, &ProjectLayerListModel::replaced, this,
                   [this] { set_offer(std::nullopt); });
  QObject::connect(&stations.catalogs, &StationLayers::installed, this,
                   [this, catalogs = &stations.catalogs] {
                     const auto* const catalog = choice_catalog(*catalogs);
                     if (offer_ and catalog != nullptr) {
                       set_offer(offer_->relisted(*catalog));
                     }
                   });
}

CompareUndo::~CompareUndo() = default;

void CompareUndo::set_offer(std::optional<ClearedCompare> offer) {
  if (offer_ != offer) {
    offer_ = std::move(offer);
    Q_EMIT offerChanged();
  }
}

void CompareUndo::clear() {
  // Before the last member takes the range with it.
  const CompareRange* const range = data_->range();
  const std::optional<core::QueryRange> asked =
      range != nullptr ? std::optional{asked_of(*range)} : std::nullopt;
  if (auto cleared = ClearedCompare::make(set_->clear(), asked)) {
    set_offer(std::move(cleared));
  }
}

void CompareUndo::undo() {
  // The first station that comes back ends the offer.
  const std::optional<ClearedCompare> back = offer_;
  if (not back) {
    return;
  }
  set_->put_back(back->members());
  // The members' fetches start on the next turn, over this range then.
  if (back->asked()) {
    data_->set_range(*back->asked());
  }
}

}  // namespace mov::app
