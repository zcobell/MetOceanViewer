// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `fetch`: the catalog, the selection, the memory bound, then the stations'
// fetches (at most four at a time), then one output written on the writer
// pool (docs/providers-design.md section 9.2).

#include <QFuture>
#include <QString>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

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
#include "mov/core/station.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/ndbc.hpp"
#include "mov/fetch/spec/usgs.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/text_file.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/describe.hpp"
#include "mov/providers/network.hpp"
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

/// One station's data, as the output takes it.
using Payload = std::variant<StationColumns, io::DailyAtStation>;

struct StationDone {
  StationOutcome outcome;
  std::optional<Payload> payload{};
};

/// The output, written (or formatted) on the writer pool: its warnings and
/// what goes to standard output, or why it failed.
struct Delivered {
  std::vector<Diagnostic> warnings;
  std::string standard_output;
};
using Delivery = std::expected<Delivered, Diagnostic>;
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

Payload payload_of(core::FileStation station, providers::CoopsValue value,
                   const CoopsFetch& f) {
  return StationColumns{.station = std::move(station),
                        .columns = columns_of(std::move(value.data), f.choice)};
}

Payload payload_of(core::FileStation station, providers::NdbcValue value,
                   const NdbcFetch& f) {
  return StationColumns{
      .station = std::move(station),
      .columns = columns_of(std::move(value.data), f.columns)};
}

Payload payload_of(core::FileStation station, providers::UsgsValue value,
                   const UsgsFetch& f) {
  return std::visit(core::Overloaded{[&](core::TimeSeries&& s) -> Payload {
                                       std::vector<core::TimeSeries> columns;
                                       columns.push_back(std::move(s));
                                       return StationColumns{
                                           .station = std::move(station),
                                           .columns = std::move(columns),
                                           .sublocation = sublocation_of(f)};
                                     },
                                     [&](core::DailySeries&& d) -> Payload {
                                       return io::DailyAtStation{
                                           .station = std::move(station),
                                           .data = std::move(d),
                                           .sublocation = sublocation_of(f)};
                                     }},
                    std::move(value.data));
}

bool has_data(const Payload& payload) {
  return std::visit(
      core::Overloaded{
          [](const StationColumns& c) { return has_samples(c.columns); },
          [](const io::DailyAtStation& d) { return not d.data.empty(); }},
      payload);
}

// ---- the output -------------------------------------------------------------

Diagnostic assemble_problem(const AssembleError& error) {
  return std::visit(
      core::Overloaded{
          [](const UnitConflict& c) {
            return Diagnostic{
                .severity = Severity::error,
                .code = "unit_conflict",
                .message = std::format(
                    "station {}: its {} is in a unit that does not convert to "
                    "the unit of the stations before it",
                    c.station.view(), core::token(c.quantity)),
                .subject = std::string{c.station.view()}};
          },
          [](const core::TableError&) {
            return Diagnostic{.severity = Severity::error,
                              .code = "table",
                              .message =
                                  "the stations' series do not make one "
                                  "table (an internal error)"};
          }},
      error);
}

/// One station's data in `units` (decision 42), or every series refused.
std::expected<Payload, Problems> in_units(Payload payload,
                                          core::UnitSystem units) {
  return std::visit(
      [&]<class Station>(
          Station&& station) -> std::expected<Payload, Problems> {
        std::vector<std::remove_cvref_t<Station>> one;
        one.push_back(std::forward<Station>(station));
        return in_system(std::move(one), units)
            .transform([](auto converted) {
              return Payload{std::move(converted.front())};
            })
            .transform_error([&](const std::vector<UnitRefused>& refused) {
              Problems out;
              for (const UnitRefused& r : refused) {
                out.push_back(describe(r, units));
              }
              return out;
            });
      },
      std::move(payload));
}

/// Each station's payload, by its index in the run, and what --units made
/// of it.
using Converted =
    std::vector<std::pair<std::size_t, std::expected<Payload, Problems>>>;

std::expected<SeriesData, Diagnostic> series_data(
    std::vector<Payload> payloads) {
  const bool daily =
      not payloads.empty() and
      std::holds_alternative<io::DailyAtStation>(payloads.front());
  if (daily) {
    std::vector<io::DailyAtStation> stations;
    stations.reserve(payloads.size());
    for (Payload& p : payloads) {
      stations.push_back(std::get<io::DailyAtStation>(std::move(p)));
    }
    return SeriesData{std::move(stations)};
  }
  std::vector<StationColumns> stations;
  stations.reserve(payloads.size());
  for (Payload& p : payloads) {
    stations.push_back(std::get<StationColumns>(std::move(p)));
  }
  auto table = assemble(std::move(stations));
  if (not table) {
    return std::unexpected{assemble_problem(table.error())};
  }
  return SeriesData{*std::move(table)};
}

/// Writes (or formats) the output; runs on the writer pool.
Delivery write_output(std::vector<Payload> payloads, const Output& output,
                      std::chrono::sys_seconds now,
                      const core::StopToken& stop) {
  auto data = series_data(std::move(payloads));
  if (not data) {
    return std::unexpected{std::move(data).error()};
  }
  return std::visit(
      core::Overloaded{
          [&](const FileOutput& f) -> Delivery {
            auto written = write_series(f, *data, now, stop);
            if (not written) {
              return std::unexpected{describe(written.error(), f.path)};
            }
            Delivered out;
            for (const io::Warning& w : *written) {
              out.warnings.push_back(describe(w, f.path));
            }
            return out;
          },
          [&](const StdoutOutput& o) -> Delivery {
            auto text = format_series(*data, o.format);
            if (not text) {
              return std::unexpected{describe(text.error(), {})};
            }
            Delivered out{.warnings = {},
                          .standard_output = std::move(text->value)};
            for (const io::Warning& w : text->warnings) {
              out.warnings.push_back(describe(w, {}));
            }
            return out;
          }},
      output);
}

// ---- the dry run ------------------------------------------------------------

template <class Spec>
std::expected<std::vector<QString>, fetch::Error> planned_urls(
    const typename Spec::Request& request, core::Time now) {
  auto units = Spec::initial(request, now);
  if (not units) {
    return std::unexpected{std::move(units).error()};
  }
  std::vector<QString> urls;
  for (const auto& unit : *units) {
    for (const auto& target : Spec::targets(request, unit)) {
      urls.push_back(providers::to_qurl(Spec::wire(target).target)
                         .toString(QUrl::FullyEncoded));
    }
  }
  return urls;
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
  ~FetchSession() override { stop_all(); }

  void begin() override {
    auto selection = resolve<P>(target().selection, HelpTopic::fetch);
    if (not selection) {
      return;  // reported and finished
    }
    load_catalog<P>(this, ctx_, command_.network.catalog)
        .then(this,
              [this, selection = *std::move(selection)](CatalogLoad<P> loaded) {
                on_catalog(std::move(loaded), selection);
              });
  }

  void interrupt() override {
    stop_all();
    if (not writing_) {
      finish(CommandResult{.outcome = RunOutcome::interrupted});
    }
  }

 private:
  [[nodiscard]] const F& target() const { return std::get<F>(command_.target); }

  void on_catalog(CatalogLoad<P> loaded,
                  const ResolvedSelection<P>& selection) {
    if (stopping_ or finished()) {
      return;
    }
    if (not accept(loaded)) {
      return;
    }
    auto selected =
        select_stations(loaded->catalog, selection, offer_check(target_offer()),
                        loaded->name, HelpTopic::fetch);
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
    if (auto bound = check_memory(estimated_samples(target()), stations_.size(),
                                  command_.max_samples);
        not bound) {
      usage(bound.error());
      return;
    }
    if (std::holds_alternative<DryRun>(command_.destination)) {
      dry_run();
      return;
    }
    results_.resize(stations_.size());
    launch_more();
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

  void report_left_out(std::size_t count) const {
    if (count == 0) {
      return;
    }
    report(Diagnostic{
        .severity = Severity::warning,
        .code = "not_offered",
        .message = std::format("{} station(s) of the area do not offer the "
                               "request and were left out",
                               count),
        .count = count});
  }

  void dry_run() {
    const core::Time now = ctx_.config->network.clock_start.value_or(
        core::Time{std::chrono::floor<std::chrono::milliseconds>(
            std::chrono::system_clock::now())});
    std::string out =
        std::format("# {} station(s), about {} samples each\n",
                    stations_.size(), estimated_samples(target()));
    if constexpr (std::is_same_v<F, UsgsFetch>) {
      if (ctx_.has_key) {
        out += "# every request carries X-Api-Key: (redacted)\n";
      }
    }
    out += dry_run_note(target());
    for (const auto& entry : stations_) {
      auto urls = planned(request_for(entry.station.id, target()), now);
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

  /// Starts fetches up to max_in_flight, then completes the run when every
  /// station is done. A fetch can finish at once (a range the spec
  /// refuses, say), and then its continuation runs inside then(): the
  /// station is entered in pending_ before, and the on_station that runs
  /// there calls back here only to return (launching_), so the stack does
  /// not grow with the stations and completion is decided once, below.
  void launch_more() {
    if (launching_) {
      return;
    }
    launching_ = true;
    while (not stopping_ and not finished() and
           pending_.size() < max_in_flight and next_ < stations_.size()) {
      const std::size_t i = next_++;
      QFuture<Result> future = provider_.fetch(
          request_for(stations_[i].station.id, target()), options());
      pending_.emplace(i, future);
      // Dropping then()'s future keeps the continuation; its context
      // (this session) going drops it.
      std::ignore = future.then(
          this, [this, i](Result r) { on_station(i, std::move(r)); });
    }
    launching_ = false;
    if (not stopping_ and not finished() and pending_.empty() and
        next_ == stations_.size()) {
      complete();
    }
  }

  void on_station(std::size_t i, Result r) {
    pending_.erase(i);
    if (stopping_ or finished()) {
      return;
    }
    const auto& entry = stations_[i];
    const std::string_view id = entry.station.id.value();
    if (r) {
      for (const Diagnostic& d : station_warnings(id, r->trail)) {
        report(d);
      }
      Payload payload = payload_of(core::to_file_station(entry.station),
                                   std::move(r->value), target());
      const bool data = has_data(payload);
      results_[i] = StationDone{
          .outcome = not data               ? StationOutcome::no_data
                     : lost_units(r->trail) ? StationOutcome::ok_partial
                                            : StationOutcome::ok,
          .payload =
              data ? std::optional<Payload>{std::move(payload)} : std::nullopt};
      if (not data) {
        report(no_data_warning(id));
      }
    } else if (std::holds_alternative<fetch::NoData>(r.error().error)) {
      report(no_data_warning(id));
      results_[i] = StationDone{.outcome = StationOutcome::no_data};
    } else {
      const bool strict =
          command_.network.strictness == fetch::Strictness::strict;
      report(station_diagnostic(strict ? Severity::error : Severity::warning,
                                id, r.error()));
      results_[i] = StationDone{.outcome = StationOutcome::failed};
      if (strict) {
        stop_all();
        finish(CommandResult{.outcome = RunOutcome::failed});
        return;
      }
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

  void stop_all() {
    stopping_ = true;
    for (auto& [index, future] : pending_) {
      future.cancel();  // the job sees it (§6.4) and aborts its exchanges
    }
    pending_.clear();
  }

  /// The run's outcome. With --partial a station that failed is a part
  /// left out (ok_partial) when another has data; when none has, the run
  /// failed.
  [[nodiscard]] RunOutcome outcome() const {
    std::vector<StationOutcome> outcomes;
    bool any_data = false;
    for (const auto& r : results_) {
      if (r) {  // every station is done by now
        outcomes.push_back(r->outcome);
        any_data = any_data or r->payload.has_value();
      }
    }
    if (any_data) {
      std::ranges::replace(outcomes, StationOutcome::failed,
                           StationOutcome::ok_partial);
    }
    return join(outcomes);
  }

  /// Every station is done: with --units their data is converted first
  /// (on the writer pool), since a station refused there changes the
  /// outcome; then the output is written.
  void complete() {
    if (not command_.units) {
      write(outcome());
      return;
    }
    std::vector<std::pair<std::size_t, Payload>> payloads;
    for (std::size_t i = 0; i < results_.size(); ++i) {
      if (auto& r = results_[i]; r and r->payload) {
        payloads.emplace_back(i, *std::move(r->payload));
        r->payload.reset();
      }
    }
    writing_ = true;
    QtConcurrent::run(ctx_.writer, [payloads = std::move(payloads),
                                    units = *command_.units]() mutable {
      Converted out;
      out.reserve(payloads.size());
      for (auto& [i, payload] : payloads) {
        out.emplace_back(i, in_units(std::move(payload), units));
      }
      return out;
    }).then(this, [this](Converted converted) {
      on_converted(std::move(converted));
    });
  }

  /// A station --units refused is a station that failed
  /// (`unit_not_converted`): with --partial it is left out with a warning,
  /// else the run fails with every refusal reported and nothing written.
  void on_converted(Converted converted) {
    writing_ = false;
    if (stopping_) {
      finish(CommandResult{.outcome = RunOutcome::interrupted});
      return;
    }
    const bool strict =
        command_.network.strictness == fetch::Strictness::strict;
    bool refused = false;
    for (auto& [i, payload] : converted) {
      if (payload) {
        if (auto& r = results_[i]; r) {  // it had this payload
          r->payload = *std::move(payload);
        }
        continue;
      }
      refused = true;
      for (Diagnostic d : payload.error()) {
        d.severity = strict ? Severity::error : Severity::warning;
        report(d);
      }
      results_[i] = StationDone{.outcome = StationOutcome::failed};
    }
    if (strict and refused) {
      finish(CommandResult{.outcome = RunOutcome::failed});
      return;
    }
    write(outcome());
  }

  void write(RunOutcome ended) {
    if (not commits_output(ended)) {
      finish(CommandResult{.outcome = ended});
      return;
    }
    std::vector<Payload> payloads;
    for (auto& r : results_) {
      if (r and r->payload) {
        payloads.push_back(*std::move(r->payload));
      }
    }
    writing_ = true;
    const auto& output = std::get<Output>(command_.destination);
    const bool to_file = std::holds_alternative<FileOutput>(output);
    QtConcurrent::run(ctx_.writer, [payloads = std::move(payloads), output,
                                    now = ctx_.config->now(),
                                    stop = ctx_.config->interrupted]() mutable {
      return write_output(std::move(payloads), output, now, stop);
    }).then(this, [this, ended, to_file](Delivery delivered) {
      writing_ = false;
      if (not delivered) {
        if (not stopping_) {
          report(delivered.error());
        }
        finish(CommandResult{.outcome = stopping_ ? RunOutcome::interrupted
                                                  : RunOutcome::failed});
        return;
      }
      for (const Diagnostic& d : delivered->warnings) {
        report(d);
      }
      finish(CommandResult{
          .outcome = ended,
          .standard_output = std::move(delivered->standard_output),
          .committed = to_file});
    });
  }

  FetchCommand command_;
  Provider provider_;
  std::vector<io::CatalogEntry<P>> stations_;
  std::vector<std::optional<StationDone>> results_;
  // The provider's future of each station in flight, by index: what
  // stop_all() cancels.
  std::map<std::size_t, QFuture<void>> pending_;
  bool launching_{false};
  std::size_t next_{0};
  bool stopping_{false};
  bool writing_{false};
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
