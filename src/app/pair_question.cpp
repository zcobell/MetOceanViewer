// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/pair_question.hpp"

#include <cstddef>
#include <optional>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/estimate.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] bool same_choice(const std::optional<view::MemberChoice>& a,
                               const std::optional<view::MemberChoice>& b) {
  return a and b
             ? view::same_choice(view::saved_choice(*a), view::saved_choice(*b))
             : a.has_value() == b.has_value();
}

/// What of `gauge` is asked for `what`; nullopt for a layer's station, and for
/// a quantity that no network has.
[[nodiscard]] std::optional<view::SeriesOfGauge> series_of_gauge(
    const view::StationRef& gauge, const view::ComparedWith& what) {
  const auto series = std::visit(
      core::Overloaded{[](const core::QuantityId& quantity) {
                         const auto* const known =
                             std::get_if<core::Quantity>(&quantity);
                         return known != nullptr
                                    ? std::optional{view::GaugeSeries{*known}}
                                    : std::nullopt;
                       },
                       [](view::PredictedTide tide) {
                         return std::optional{view::GaugeSeries{tide}};
                       }},
      what);
  const auto ref = std::visit(
      core::Overloaded{[](const view::ProjectStationRef&) {
                         return std::optional<view::GaugeRef>{};
                       },
                       []<class P>(const view::CatalogRef<P>& catalog) {
                         return std::optional<view::GaugeRef>{catalog};
                       }},
      gauge);
  return ref and series ? std::optional{view::SeriesOfGauge{.gauge = *ref,
                                                            .series = *series}}
                        : std::nullopt;
}

}  // namespace

bool operator==(const PairQuestion& a, const PairQuestion& b) {
  return same_series(a, b) and a.range == b.range;
}

bool same_series(const PairQuestion& a, const PairQuestion& b) {
  return a.series == b.series and
         same_choice(a.choice.first, b.choice.first) and
         same_choice(a.choice.if_none, b.choice.if_none);
}

bool answers(const PairQuestion& asked, const PairQuestion& question) {
  return same_series(asked, question) and asked.range.contains(question.range);
}

fetch::Host host_of(const view::GaugeRef& gauge) {
  return std::visit(
      core::Overloaded{[](const view::CatalogRef<core::provider::Coops>&) {
                         return fetch::host_of(fetch::Origin::coops_data);
                       },
                       [](const view::CatalogRef<core::provider::Usgs>&) {
                         return fetch::host_of(fetch::Origin::usgs);
                       },
                       [](const view::CatalogRef<core::provider::Ndbc>&) {
                         return fetch::host_of(fetch::Origin::ndbc);
                       }},
      gauge);
}

std::optional<PairQuestion> pair_question(
    const view::PairingInputs& inputs, const view::Paired& paired,
    const core::TimeRange& range,
    const std::optional<core::coops::Datum>& picked) {
  return series_of_gauge(paired.station, paired.against)
      .and_then([&](const view::SeriesOfGauge& series) {
        return view::observed_choice(inputs, paired.station, paired.against,
                                     range, picked)
            .transform([&](view::ObservedChoice choice) {
              return PairQuestion{.choice = std::move(choice),
                                  .series = series,
                                  .range = range};
            });
      });
}

view::RequestState pair_request(const view::MemberChoice& asked,
                                const core::TimeRange& range) {
  return {.range = core::Between{.range = range},
          .station = view::station_choice(asked)};
}

std::size_t requests_of(const PairQuestion& question, core::Time now) {
  return std::visit(
      core::Overloaded{[now](const core::ProviderRequest& request) {
                         return fetch::first_requests(request, now);
                       },
                       [&question](const view::SeriesFirst&) {
                         return 1 +
                                core::split(question.range,
                                            core::usgs::max_continuous_window)
                                    .size();
                       },
                       [](const auto&) { return std::size_t{0}; }},
      view::edited_request(pair_request(question.choice.first, question.range),
                           now));
}

}  // namespace mov::app
