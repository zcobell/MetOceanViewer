// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `fetch`: the catalog, the selection, the memory bound, then the stations'
// fetches (at most four at a time), then one task on the writer queue that
// converts (--units), decides the outcome and writes the output
// (docs/providers-design.md section 9.2).

#include <QFuture>
#include <QString>
#include <QUrl>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "load_catalog.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/fetch_plan.hpp"
#include "mov/cli/fetched.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/run.hpp"
#include "mov/cli/selection.hpp"
#include "mov/cli/series_output.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/station.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/estimate.hpp"
#include "mov/fetch/plan/networks.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/gauge.hpp"
#include "mov/fetch/spec/ndbc.hpp"
#include "mov/fetch/spec/series.hpp"
#include "mov/fetch/spec/usgs.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/text_file.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/gauge_provider.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/providers/url.hpp"
#include "session.hpp"

namespace mov::cli::qt::detail {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// How many stations are fetched at once (section 9.2); the origin gates
/// bound the exchanges below that.
constexpr std::size_t max_in_flight = 4;

template <class F>
struct Traits;
template <>
struct Traits<CoopsFetch> {
  using P = Coops;
  using Provider = providers::CoopsProvider;
};
template <>
struct Traits<UsgsFetch> {
  using P = Usgs;
  using Provider = providers::UsgsProvider;
};
template <>
struct Traits<NdbcFetch> {
  using P = Ndbc;
  using Provider = providers::NdbcProvider;
};

template <core::PlainGauge P_>
struct Traits<GaugeFetch<P_>> {
  using P = P_;
  using Provider = providers::GaugeProvider<P>;
};

template <class F>
inline constexpr bool asks_plain_gauge =
    core::PlainGauge<typename Traits<F>::P>;

template <class F>
struct AskedOf {
  using Request = decltype(request_for(
      std::declval<const core::StationId<typename Traits<F>::P>&>(),
      std::declval<const F&>()));
};
template <core::PlainGauge P>
struct AskedOf<GaugeFetch<P>> {
  using Request = core::gauge::Request<P>;
};

/// The request of the entry's station.
template <class F>
std::expected<typename AskedOf<F>::Request, core::gauge::NotOffered> request_to(
    const io::CatalogEntry<typename Traits<F>::P>& entry, const F& f) {
  if constexpr (asks_plain_gauge<F>) {
    return request_for(entry, f);
  } else {
    return request_for(entry.station.id, f);
  }
}

/// Requests done of requests known, over the stations of a run (`--progress`).
struct RequestCount {
  std::uint64_t done{0};
  std::uint64_t total{0};
  friend constexpr bool operator==(const RequestCount&,
                                   const RequestCount&) = default;
};

/// One station's data, as the output takes it.
using Payload = std::variant<io::StationColumns, io::DailyAtStation>;

struct StationDone {
  StationOutcome outcome;
  std::optional<Payload> payload{};
};

/// Every series of one station that --units refused.
using Problems = std::vector<Diagnostic>;

// ---- values to payloads -----------------------------------------------------

std::optional<core::usgs::Sublocation> sublocation_of(const UsgsFetch& f) {
  const auto* continuous = std::get_if<UsgsContinuousQuery>(&f.query);
  if (continuous != nullptr) {
    const auto* p = std::get_if<core::usgs::ByParameter>(&continuous->series);
    return p != nullptr ? p->sublocation : std::nullopt;
  }
  const auto& daily = std::get<UsgsDailyQuery>(f.query);
  const auto* p = std::get_if<core::usgs::DailyByParameter>(&daily.series);
  return p != nullptr ? p->sublocation : std::nullopt;
}

/// A station's data as its output takes them, or why not, and what to warn of.
struct Delivered {
  std::expected<Payload, Diagnostic> payload;
  std::vector<Diagnostic> warnings{};
};

Payload payload_of(const io::CatalogEntry<Coops>& entry,
                   providers::CoopsValue value, const CoopsFetch& f) {
  return io::StationColumns{
      .station = core::to_file_station(entry.station),
      .columns = columns_of(std::move(value.data), f.choice)};
}

Payload payload_of(const io::CatalogEntry<Ndbc>& entry,
                   providers::NdbcValue value, const NdbcFetch& f) {
  return io::StationColumns{
      .station = core::to_file_station(entry.station),
      .columns = columns_of(std::move(value.data), f.columns)};
}

Payload payload_of(const io::CatalogEntry<Usgs>& entry,
                   providers::UsgsValue value, const UsgsFetch& f) {
  core::FileStation station = core::to_file_station(entry.station);
  return std::visit(
      core::Overloaded{
          [&](std::vector<core::TimeSeries>&& columns) -> Payload {
            return io::StationColumns{.station = std::move(station),
                                      .columns = std::move(columns),
                                      .sublocation = sublocation_of(f)};
          },
          [&](core::DailySeries&& d) -> Payload {
            return io::DailyAtStation{.station = std::move(station),
                                      .data = std::move(d),
                                      .sublocation = sublocation_of(f)};
          }},
      fetch::series_of(std::move(value.data)));
}

template <class P, class Value, class F>
Delivered delivered(const io::CatalogEntry<P>& entry, Value value, const F& f) {
  if constexpr (core::PlainGauge<P>) {
    const std::string_view id = entry.station.id.value();
    auto columns =
        columns_of(std::move(value.data), entry.caps.series, f.datum);
    if (not columns) {
      return {.payload = std::unexpected{describe(columns.error(), id)}};
    }
    Delivered out{.payload = io::StationColumns{
                      .station = core::to_file_station(entry.station),
                      .columns = std::move(columns->columns)}};
    if (columns->gaps_before) {
      out.warnings.push_back(height_unknown_before(*columns->gaps_before, id));
    }
    std::ranges::transform(columns->without_datum,
                           std::back_inserter(out.warnings),
                           [&](const core::gauge::SeriesKey& series) {
                             return datum_not_applied(series, id);
                           });
    return out;
  } else {
    return {.payload = payload_of(entry, std::move(value), f)};
  }
}

bool has_data(const Payload& payload) {
  return std::visit(
      core::Overloaded{
          [](const io::StationColumns& c) { return has_samples(c.columns); },
          [](const io::DailyAtStation& d) { return not d.data.empty(); }},
      payload);
}

// ---- the output -------------------------------------------------------------

/// One station's data in `units` (decision 42), or every series refused.
std::expected<Payload, Problems> in_units(Payload payload,
                                          core::UnitSystem units) {
  return std::visit(
      [&]<class Station>(
          Station&& station) -> std::expected<Payload, Problems> {
        std::vector<std::remove_cvref_t<Station>> one;
        one.push_back(std::forward<Station>(station));
        return io::in_system(std::move(one), units)
            .transform([](auto converted) {
              return Payload{std::move(converted.front())};
            })
            .transform_error([&](const std::vector<io::UnitRefused>& refused) {
              return core::to_vector(
                  refused |
                  std::views::transform([&](const io::UnitRefused& r) {
                    return describe(r, units);
                  }));
            });
      },
      std::move(payload));
}

/// Each payload's T: every payload holds a T (one run is all daily values
/// or all instants).
template <class T>
std::vector<T> alternatives(std::vector<Payload> payloads) {
  return core::to_vector(payloads | std::views::transform([](Payload& p) {
                           return std::get<T>(std::move(p));
                         }));
}

std::expected<SeriesData, Diagnostic> series_data(
    std::vector<Payload> payloads) {
  const bool daily =
      not payloads.empty() and
      std::holds_alternative<io::DailyAtStation>(payloads.front());
  if (daily) {
    return SeriesData{alternatives<io::DailyAtStation>(std::move(payloads))};
  }
  auto table =
      io::assemble(alternatives<io::StationColumns>(std::move(payloads)));
  if (not table) {
    return std::unexpected{describe(table.error())};
  }
  return SeriesData{*std::move(table)};
}

/// The run's outcome. With --partial a station that failed is a part left
/// out (ok_partial) when another has data; when none has, the run failed.
RunOutcome outcome_of(const std::vector<std::optional<StationDone>>& results) {
  // Every station is done by now.
  auto outcomes = core::to_vector(
      results |
      std::views::filter([](const auto& r) { return r.has_value(); }) |
      std::views::transform([](const auto& r) { return r->outcome; }));
  const bool any_data = std::ranges::any_of(
      results, [](const auto& r) { return r and r->payload.has_value(); });
  if (any_data) {
    std::ranges::replace(outcomes, StationOutcome::failed,
                         StationOutcome::ok_partial);
  }
  return join(outcomes);
}

/// What the writer task takes: every station's result, and how to end.
struct Closing {
  std::vector<std::optional<StationDone>> results;
  std::optional<core::UnitSystem> units;
  bool strict;
  Output output;
  std::chrono::sys_seconds now;
  core::StopToken stop;
  WriteSeries write_series;
};

/// --units on every station with data, the flag polled between stations.
/// A station --units refused is a station that failed
/// (`unit_not_converted`): with --partial it is left out with a warning,
/// else the run fails with every refusal reported and nothing written.
/// How the run ends here, or nullopt: it goes on to its output.
std::optional<RunOutcome> convert(Closing& c, core::UnitSystem units,
                                  std::vector<Diagnostic>& diagnostics) {
  bool refused = false;
  for (auto& r : c.results) {
    if (c.stop.stop_requested()) {
      return RunOutcome::interrupted;
    }
    if (not r or not r->payload) {
      continue;
    }
    auto converted = in_units(*std::move(r->payload), units);
    if (converted) {
      r->payload = *std::move(converted);
      continue;
    }
    refused = true;
    for (Diagnostic d : converted.error()) {
      d.severity = c.strict ? Severity::error : Severity::warning;
      diagnostics.push_back(std::move(d));
    }
    r = StationDone{.outcome = StationOutcome::failed};
  }
  if (c.strict and refused) {
    return RunOutcome::failed;
  }
  return std::nullopt;
}

/// Writes the output to its file, or formats it for standard output.
Ending deliver_output(std::vector<Payload> payloads, const Closing& c,
                      RunOutcome ended, std::vector<Diagnostic> diagnostics) {
  auto data = series_data(std::move(payloads));
  if (not data) {
    diagnostics.push_back(std::move(data).error());
    return Ending{.diagnostics = std::move(diagnostics),
                  .result = CommandResult{.outcome = RunOutcome::failed}};
  }
  const auto failed = [&](const io::Error& e,
                          const std::filesystem::path& path) {
    if (std::holds_alternative<io::Cancelled>(e)) {
      return Ending{
          .diagnostics = std::move(diagnostics),
          .result = CommandResult{.outcome = RunOutcome::interrupted}};
    }
    diagnostics.push_back(describe(e, path));
    return Ending{.diagnostics = std::move(diagnostics),
                  .result = CommandResult{.outcome = RunOutcome::failed}};
  };
  return std::visit(
      core::Overloaded{
          [&](const FileOutput& f) -> Ending {
            auto written = c.write_series(f, *data, c.now, c.stop);
            if (not written) {
              return failed(written.error(), f.path);
            }
            std::ranges::move(described(written->warnings, f.path),
                              std::back_inserter(diagnostics));
            if (written->not_durable) {
              // The file is in place, and may not survive a crash.
              diagnostics.push_back(
                  describe(io::Error{*written->not_durable}, f.path));
              return Ending{
                  .diagnostics = std::move(diagnostics),
                  .result = CommandResult{.outcome = RunOutcome::failed,
                                          .committed = true}};
            }
            return Ending{
                .diagnostics = std::move(diagnostics),
                .result = CommandResult{.outcome = ended, .committed = true}};
          },
          [&](const StdoutOutput& o) -> Ending {
            auto text = format_series(*data, o.format, c.stop);
            if (not text) {
              return failed(text.error(), {});
            }
            std::ranges::move(described(text->warnings, {}),
                              std::back_inserter(diagnostics));
            return Ending{.diagnostics = std::move(diagnostics),
                          .result = CommandResult{
                              .outcome = ended,
                              .standard_output = std::move(text->value)}};
          }},
      c.output);
}

/// Every station is done: --units, the outcome, then the output. Runs on
/// the writer queue (complete() ends a run with no data without it).
Ending close_run(Closing c) {
  std::vector<Diagnostic> diagnostics;
  if (const auto units = c.units) {
    if (const auto stopped = convert(c, *units, diagnostics)) {
      return Ending{.diagnostics = std::move(diagnostics),
                    .result = CommandResult{.outcome = *stopped}};
    }
  }
  const RunOutcome ended = outcome_of(c.results);
  if (not commits_output(ended)) {
    return Ending{.diagnostics = std::move(diagnostics),
                  .result = CommandResult{.outcome = ended}};
  }
  auto payloads = core::to_vector(
      c.results |
      std::views::filter([](const auto& r) { return r and r->payload; }) |
      std::views::transform([](auto& r) { return *std::move(r->payload); }));
  return deliver_output(std::move(payloads), c, ended, std::move(diagnostics));
}

// ---- the dry run ------------------------------------------------------------

template <class Spec>
std::expected<std::vector<QString>, fetch::Error> planned_urls(
    const typename Spec::Request& request, core::Time now) {
  auto units = Spec::initial(request, now);
  if (not units) {
    return std::unexpected{std::move(units).error()};
  }
  return core::to_vector(
      *units | std::views::transform([&request](const auto& unit) {
        return Spec::targets(request, unit);
      }) |
      std::views::join | std::views::transform([](const auto& target) {
        return providers::to_qurl(Spec::wire(target).target)
            .toString(QUrl::FullyEncoded);
      }));
}

auto planned(const core::coops::Request& r, core::Time now) {
  return planned_urls<fetch::coops::DataSpec>(r, now);
}

auto planned(const core::ndbc::StdMet& r, core::Time now) {
  return planned_urls<fetch::ndbc::StdMetSpec>(r, now);
}

/// USGS: the first stage only (the site's series); the data requests
/// depend on what it returns.
std::expected<std::vector<QString>, fetch::Error> planned(
    const core::usgs::Request& r, core::Time now) {
  return std::visit(
      [&](const auto& c) {
        using C = std::remove_cvref_t<decltype(c)>;
        return planned_urls<fetch::usgs::SeriesSpec<C>>(c, now);
      },
      r);
}

/// The first stage's: what a network asks for first.
template <core::PlainGauge P>
auto planned(const core::gauge::Request<P>& r, core::Time now) {
  using Plan = typename fetch::gauge::Network<P>::Plan;
  return planned_urls<std::tuple_element_t<0, typename Plan::Specs>>(r, now);
}

template <core::PlainGauge P>
std::string_view dry_run_note(const GaugeFetch<P>& /*f*/) {
  return std::tuple_size_v<typename fetch::gauge::Network<P>::Plan::Specs> > 1
             ? "# what is there first; the data requests follow from it\n"
             : "";
}
std::string_view dry_run_note(const CoopsFetch& /*f*/) { return ""; }
std::string_view dry_run_note(const UsgsFetch& /*f*/) {
  return "# each site's series first; the data requests follow from them\n";
}
std::string_view dry_run_note(const NdbcFetch& /*f*/) {
  return "# a missing file falls back to the next source\n";
}

// ---- the session ------------------------------------------------------------

template <class F>
class FetchSession final : public Session {
 public:
  using P = typename Traits<F>::P;
  using Provider = typename Traits<F>::Provider;
  using Value = typename Provider::Value;
  using Result = providers::Result<Value>;

  FetchSession(RunContext context, FetchCommand command,
               std::function<void(CommandResult)> done)
      : Session{std::move(context), std::move(done)},
        command_{std::move(command)},
        provider_{*ctx_.network} {}

  FetchSession(const FetchSession&) = delete;
  FetchSession& operator=(const FetchSession&) = delete;
  FetchSession(FetchSession&&) = delete;
  FetchSession& operator=(FetchSession&&) = delete;
  /// A session replaced or destroyed mid-run cancels its fetches.
  ~FetchSession() override { cancel_pending(); }

  void begin() override {
    auto selection = resolve_or_finish<P>(target().selection, HelpTopic::fetch);
    if (not selection) {
      return;  // reported and finished
    }
    std::ignore = load_catalog<P>(this, ctx_, command_.network.catalog)
                      .then(this, [this, selection = *std::move(selection)](
                                      QFuture<CatalogLoad<P>> f) {
                        on_catalog(providers::take_finished(f), selection);
                      });
  }

 private:
  [[nodiscard]] const F& target() const { return std::get<F>(command_.target); }

  void on_catalog(CatalogLoad<P> loaded,
                  const ResolvedSelection<P>& selection) {
    if (not running() or not accept(loaded)) {
      return;
    }
    auto selected =
        select_stations(loaded->catalog, selection, offer_check(target_offer()),
                        target().types, loaded->name, HelpTopic::fetch);
    if (not selected) {
      usage(selected.error());
      return;
    }
    stations_ = std::move(selected->entries);
    report_left_out(selected->not_offered);
    if (stations_.empty()) {
      report(Diagnostic{.severity = Severity::warning,
                        .code = "no_station",
                        .message = "no station of the selection offers the "
                                   "request"});
      finish(CommandResult{.outcome = RunOutcome::no_data});
      return;
    }
    auto requests = core::traverse(stations_, [this](const auto& entry) {
      return request_to(entry, target())
          .transform_error([&](const core::gauge::NotOffered& none) {
            return station_diagnostic(
                Severity::error, entry.station.id.value(),
                fetch::Failure{.error = fetch::UnknownSeries{none.series},
                               .unit = std::nullopt});
          });
    });
    if (not requests) {
      // The selection keeps only stations that offer what is asked for.
      report(requests.error());
      finish(CommandResult{.outcome = RunOutcome::failed});
      return;
    }
    requests_ = *std::move(requests);
    if (auto bound =
            check_memory(per_station(), stations_.size(), command_.max_samples);
        not bound) {
      usage(bound.error());
      return;
    }
    if (std::holds_alternative<DryRun>(command_.destination)) {
      dry_run();
      return;
    }
    results_.resize(stations_.size());
    station_progress_.assign(stations_.size(), fetch::Units{});
    launch_more();
  }

  /// One station's estimate (every station's request has the same shape).
  [[nodiscard]] std::uint64_t per_station() const {
    return fetch::estimated_samples(requests_.front());
  }

  [[nodiscard]] const auto& target_offer() const {
    if constexpr (std::is_same_v<F, CoopsFetch>) {
      return target().choice;
    } else if constexpr (std::is_same_v<F, UsgsFetch>) {
      return target().query;
    } else {
      return target();
    }
  }

  void report_left_out(const NotOffered& left_out) const {
    const std::size_t count = left_out.total();
    if (count == 0) {
      return;
    }
    report(Diagnostic{
        .severity = Severity::warning,
        .code = "not_offered",
        .message = std::format("{} station(s) of the area do not offer the "
                               "request and were left out (by --type: {})",
                               count, by_type_text(left_out)),
        .count = count});
  }

  void dry_run() {
    const core::Time now = clock_of(*ctx_.config);
    std::string out = std::format("# {} station(s), about {} samples each\n",
                                  stations_.size(), per_station());
    if constexpr (std::is_same_v<F, UsgsFetch>) {
      if (ctx_.has_key) {
        out += "# every request carries X-Api-Key: (redacted)\n";
      }
    }
    out += dry_run_note(target());
    for (const auto& [entry, request] : std::views::zip(stations_, requests_)) {
      auto urls = planned(request, now);
      if (not urls) {
        report(station_diagnostic(
            Severity::error, entry.station.id.value(),
            fetch::Failure{.error = std::move(urls).error(), .unit = {}}));
        finish(CommandResult{.outcome = RunOutcome::failed});
        return;
      }
      for (const QString& url : *urls) {
        out +=
            std::format("{} {}\n", entry.station.id.value(), url.toStdString());
      }
    }
    finish(CommandResult{.outcome = RunOutcome::ok,
                         .standard_output = std::move(out)});
  }

  [[nodiscard]] providers::FetchOptions options() const {
    using std::chrono::milliseconds;
    const auto& timeout = command_.network.timeout;
    return providers::FetchOptions{
        .priority = fetch::Priority::interactive,
        .strictness = command_.network.strictness,
        .timeout =
            timeout ? std::optional<milliseconds>{*timeout} : std::nullopt,
        .retry = std::nullopt};
  }

  [[nodiscard]] bool strict() const {
    return command_.network.strictness == fetch::Strictness::strict;
  }

  /// Starts fetches up to max_in_flight, then completes the run when every
  /// station is done. A fetch can finish at once (a range the spec
  /// refuses, say), and then its stage runs inside keep(): the
  /// station is entered in pending_ before, and the on_station that runs
  /// there calls back here only to return (launching_), so the stack does
  /// not grow with the stations and completion is decided once, below.
  void launch_more() {
    if (launching_) {
      return;
    }
    launching_ = true;
    while (running() and pending_.size() < max_in_flight and
           next_ < stations_.size()) {
      const std::size_t i = next_++;
      // The kept chain is what cancel_pending() cancels (the cancel
      // reaches the provider's job). The station is entered before keep(),
      // which may run the stage at once; that erases the entry (or clears
      // them all), and then the chain is not kept.
      pending_.emplace(i, providers::KeptChain{});
      auto head = provider_.fetch(requests_[i], options());
      // keep() delivers the last count to on_progress before the stage, even
      // synchronously inside this call; on_progress only records and prints,
      // so it does not re-enter launch_more().
      providers::KeptChain chained = providers::keep(
          std::move(head), *this,
          [this, i](QFuture<Result> f) {
            on_station(i, providers::take_finished(f));
          },
          [this, i](const fetch::Progress& latest) {
            on_progress(i, latest.units);
          });
      if (const auto it = pending_.find(i); it != pending_.end()) {
        it->second = std::move(chained);
      }
    }
    launching_ = false;
    if (running() and pending_.empty() and next_ == stations_.size()) {
      complete();
    }
  }

  /// `--progress`: one line when the requests done or known, summed over
  /// the stations started so far, change. A request that failed counts as
  /// finished. A finished station keeps its last count; one that makes no
  /// request reports none and adds nothing. keep() always delivers the last
  /// count before the station's result, and nothing after it or a cancel.
  void on_progress(std::size_t station_index, fetch::Units latest) {
    if (running()) {
      record_progress(station_index, latest);
    }
  }

  void record_progress(std::size_t station_index, fetch::Units latest) {
    fetch::Units& previous = station_progress_[station_index];
    sum_ = RequestCount{.done = sum_.done - previous.done + latest.done,
                        .total = sum_.total - previous.total + latest.total};
    previous = latest;
    if (sum_.total == 0 or sum_ == printed_) {
      return;
    }
    printed_ = sum_;
    ctx_.reporter->progress(
        std::format("fetch: {} of {} requests\n", sum_.done, sum_.total));
  }

  void on_station(std::size_t station_index, Result r) {
    pending_.erase(station_index);
    if (not running()) {
      return;
    }
    const auto& entry = stations_[station_index];
    const std::string_view id = entry.station.id.value();
    if (r) {
      for (const Diagnostic& d : station_warnings(id, r->trail)) {
        report(d);
      }
      Delivered made = delivered(entry, std::move(r->value), target());
      std::ranges::for_each(made.warnings,
                            [this](const Diagnostic& d) { report(d); });
      if (not made.payload) {
        failed(station_index, std::move(made.payload).error());
        return;
      }
      Payload payload = *std::move(made.payload);
      const bool data = has_data(payload);
      const bool partial = not fetch::lost_units(r->trail).empty();
      results_[station_index] = StationDone{
          .outcome = not data  ? StationOutcome::no_data
                     : partial ? StationOutcome::ok_partial
                               : StationOutcome::ok,
          .payload =
              data ? std::optional<Payload>{std::move(payload)} : std::nullopt};
      if (not data) {
        report(no_data_warning(id));
      }
    } else if (std::holds_alternative<fetch::NoData>(r.error().error)) {
      report(no_data_warning(id));
      results_[station_index] = StationDone{.outcome = StationOutcome::no_data};
    } else {
      failed(station_index, station_diagnostic(Severity::error, id, r.error()));
      return;
    }
    launch_more();
  }

  /// A station without an output: the end of the run, or with --partial one
  /// that is left out.
  void failed(std::size_t station_index, Diagnostic why) {
    why.severity = strict() ? Severity::error : Severity::warning;
    report(why);
    results_[station_index] = StationDone{.outcome = StationOutcome::failed};
    if (strict()) {
      cancel_pending();
      finish(CommandResult{.outcome = RunOutcome::failed});
      return;
    }
    launch_more();
  }

  static Diagnostic no_data_warning(std::string_view station) {
    return Diagnostic{
        .severity = Severity::warning,
        .code = "fetch.no_data",
        .message = std::format("station {}: no data in the range", station),
        .subject = std::string{station}};
  }

  void cancel_pending() override {
    for (auto& [index, chain] : pending_) {
      chain.cancel();  // the job sees it (§6.4), aborts its exchanges
    }
    pending_.clear();
  }

  /// Every station is done: the writer task converts (--units), decides
  /// the outcome and writes. With no data there is nothing to convert or
  /// write, and the run ends here.
  void complete() {
    Closing closing{.results = std::move(results_),
                    .units = command_.units,
                    .strict = strict(),
                    .output = {},
                    .now = ctx_.config->now(),
                    .stop = ctx_.config->interrupted,
                    .write_series = ctx_.config->write_series};
    results_.clear();
    const bool any_data = std::ranges::any_of(
        closing.results,
        [](const auto& r) { return r and r->payload.has_value(); });
    if (not any_data) {
      finish(CommandResult{.outcome = outcome_of(closing.results)});
      return;
    }
    closing.output = std::get<Output>(command_.destination);
    write_then([closing = std::move(closing)]() mutable {
      return close_run(std::move(closing));
    });
  }

  FetchCommand command_;
  Provider provider_;
  std::vector<io::CatalogEntry<P>> stations_;
  /// That of each station.
  std::vector<typename AskedOf<F>::Request> requests_;
  std::vector<std::optional<StationDone>> results_;
  // Each station in flight by index: the futures of their continuations,
  // which cancel_pending() cancels. (The catalog's load is not held: see
  // Session::cancel_pending.)
  std::map<std::size_t, providers::KeptChain> pending_;
  bool launching_{false};
  std::size_t next_{0};
  // Each station's last reported progress (sized with results_), their sum,
  // and the sum last printed.
  std::vector<fetch::Units> station_progress_;
  RequestCount sum_;
  RequestCount printed_;
};

}  // namespace

std::unique_ptr<Session> fetch_session(
    RunContext context, FetchCommand command,
    std::function<void(CommandResult)> done) {
  return std::visit(
      [&](const auto& target) -> std::unique_ptr<Session> {
        using F = std::remove_cvref_t<decltype(target)>;
        return std::make_unique<FetchSession<F>>(
            std::move(context), std::move(command), std::move(done));
      },
      command.target);
}

}  // namespace mov::cli::qt::detail
