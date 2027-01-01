// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/session_room.hpp"

#include <QFuture>
#include <QObject>
#include <QThreadPool>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/session_capture.hpp"
#include "mov/app/session_install.hpp"
#include "mov/app/session_words.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/session.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/session.hpp"

namespace mov::app {

namespace {

[[nodiscard]] Toast warning(Message message) {
  return {.kind = Toast::Kind::warning,
          .message = std::move(message),
          .origin = std::nullopt};
}

}  // namespace

SessionRoom::SessionRoom(const ProjectLayerListModel& layers,
                         NotificationListModel& toasts, std::uint64_t largest,
                         QObject* parent)
    : QObject{parent}, layers_{layers}, toasts_{toasts}, largest_{largest} {
  QObject::connect(&layers, &ProjectLayerListModel::countChanged, this,
                   &SessionRoom::weigh);
}

void SessionRoom::expect(std::span<const LayerShare> shares) {
  shares_.clear();
  std::ranges::transform(
      shares, std::inserter(shares_, shares_.end()), [](const LayerShare& of) {
        return std::pair{of.id,
                         of.share ? std::optional{*of.share} : std::nullopt};
      });
}

void SessionRoom::weigh() {
  std::erase_if(shares_, [this](const auto& share) {
    return layers_.find(share.first) == nullptr;
  });
  std::vector<view::LayerState> fresh = core::to_vector(
      layers_.layers() | std::views::filter([this](const ProjectLayer& layer) {
        return not shares_.contains(layer.id);
      }) |
      std::views::transform(&state_of));
  if (not fresh.empty()) {
    std::ranges::for_each(fresh, [this](const view::LayerState& layer) {
      shares_.emplace(layer.id, std::nullopt);
    });
    providers::run_guarded(
        *QThreadPool::globalInstance(),
        [fresh = std::move(fresh)] {
          return core::to_vector(
              fresh | std::views::transform([](const view::LayerState& layer) {
                return LayerShare{.id = layer.id,
                                  .share = view::share_of(layer)};
              }));
        },
        // A save says it if there is still no memory then.
        [](fetch::Thrown) noexcept { return std::vector<LayerShare>{}; })
        .then(this, [this](QFuture<std::vector<LayerShare>> shares) {
          on_weighed(providers::take_finished(shares));
        });
  }
  check();
}

void SessionRoom::on_weighed(std::span<const LayerShare> shares) {
  // A loop: each has a toast of its own, or a place in the sum.
  for (const LayerShare& of : shares) {
    const ProjectLayer* const layer = layers_.find(of.id);
    const auto known = shares_.find(of.id);
    if (layer == nullptr or known == shares_.end()) {
      continue;  // removed since
    }
    if (of.share) {
      known->second = *of.share;
    } else {
      toasts_.post(warning(
          session_words::no_session_holds(layer->name, of.share.error())));
    }
  }
  check();
}

void SessionRoom::check() {
  const auto sum = [this](std::uint64_t io::SessionShare::* of) {
    return std::ranges::fold_left(
        shares_ | std::views::values |
            std::views::transform(
                [of](const std::optional<io::SessionShare>& share) {
                  return share ? (*share).*of : 0;
                }),
        std::uint64_t{0}, std::plus{});
  };
  const bool too_large =
      sum(&io::SessionShare::memory) > largest_ or
      sum(&io::SessionShare::header) > io::session_limits::header_line_bytes;
  if (not std::exchange(told_, too_large) and too_large) {
    toasts_.post(warning(session_words::too_large()));
  }
}

}  // namespace mov::app
