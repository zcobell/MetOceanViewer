// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `stations list|show|build` (docs/cli.md). list and show read the catalog
// in use, or --catalog; build fetches the provider's station lists
// (CatalogBuilder) and writes a catalog file: how the snapshots in
// data/stations/ are made (tools/update_station_snapshot.sh).

#include <QFuture>
#include <algorithm>
#include <chrono>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "load_catalog.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/run.hpp"
#include "mov/cli/selection.hpp"
#include "mov/cli/station_list.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/type_list.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/text_file.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/take_finished.hpp"
#include "session.hpp"

namespace mov::cli::qt::detail {

namespace {

Diagnostic format_problem(const io::FormatError& error) {
  return describe(io::Error{error}, {});
}

// ---- list and show ----------------------------------------------------------

template <io::CatalogProvider P>
Diagnostic no_station_of_types(core::TypeSet types) {
  return Diagnostic{
      .severity = Severity::warning,
      .code = "no_data",
      .message = std::format("no station selected is of --type {}",
                             types_text<P>(types)),
      .subject = {},
      .count = 1};
}

template <io::CatalogProvider P>
class ListSession final : public Session {
 public:
  ListSession(RunContext context, StationsList<P> list,
              std::optional<std::filesystem::path> catalog,
              std::function<void(CommandResult)> done)
      : Session{std::move(context), std::move(done)},
        list_{std::move(list)},
        catalog_{std::move(catalog)} {}

  void begin() override {
    std::optional<ResolvedSelection<P>> selection;
    if (list_.selection) {
      selection = resolve_or_finish<P>(*list_.selection, HelpTopic::stations);
      if (not selection) {
        return;  // reported and finished
      }
    }
    std::ignore = load_catalog<P>(this, ctx_, catalog_)
                      .then(this, [this, selection = std::move(selection)](
                                      QFuture<CatalogLoad<P>> f) {
                        on_catalog(providers::take_finished(f), selection);
                      });
  }

 private:
  void cancel_pending() override {}  // a load only (Session::cancel_pending)

  void on_catalog(CatalogLoad<P> loaded,
                  const std::optional<ResolvedSelection<P>>& selection) {
    if (not running() or not accept(loaded)) {
      return;
    }
    const auto& catalog = loaded->catalog;
    const auto of_types = [types = list_.types](const io::CatalogEntry<P>& e) {
      return has_any_type(e, types);
    };
    std::vector<io::CatalogEntry<P>> entries;
    if (selection) {
      auto selected =
          select_stations(catalog, *selection, offers_anything<P>(),
                          list_.types, loaded->name, HelpTopic::stations);
      if (not selected) {
        usage(selected.error());
        return;
      }
      entries = std::move(selected->entries);
      const bool selected_some = not entries.empty();
      std::erase_if(entries, std::not_fn(of_types));
      if (selected_some and entries.empty()) {
        // Else an explicit --station that --type rules out lists nothing,
        // silently.
        report(no_station_of_types<P>(list_.types));
      }
    } else {
      std::ranges::copy_if(catalog.entries(), std::back_inserter(entries),
                           of_types);
    }
    auto text = format_station_list<P>(
        catalog.header(), std::span<const io::CatalogEntry<P>>{entries},
        list_.format);
    if (not text) {
      report(format_problem(text.error()));
      finish(CommandResult{.outcome = RunOutcome::failed});
      return;
    }
    finish(CommandResult{
        .outcome = entries.empty() ? RunOutcome::no_data : RunOutcome::ok,
        .standard_output = *std::move(text)});
  }

  StationsList<P> list_;
  std::optional<std::filesystem::path> catalog_;
};

template <io::CatalogProvider P>
class ShowSession final : public Session {
 public:
  ShowSession(RunContext context, StationsShow<P> show,
              std::optional<std::filesystem::path> catalog,
              std::function<void(CommandResult)> done)
      : Session{std::move(context), std::move(done)},
        show_{std::move(show)},
        catalog_{std::move(catalog)} {}

  void begin() override {
    std::ignore = load_catalog<P>(this, ctx_, catalog_)
                      .then(this, [this](QFuture<CatalogLoad<P>> f) {
                        on_catalog(providers::take_finished(f));
                      });
  }

 private:
  void cancel_pending() override {}  // a load only (Session::cancel_pending)

  void on_catalog(CatalogLoad<P> loaded) {
    if (not running() or not accept(loaded)) {
      return;
    }
    const auto* entry = loaded->catalog.find(show_.station);
    if (entry == nullptr) {
      usage(UsageError{.code = UsageErrc::not_in_catalog,
                       .subject = std::string{show_.station.value()},
                       .expected = loaded->name,
                       .topic = HelpTopic::stations});
      return;
    }
    auto text =
        format_station_show<P>(loaded->catalog.header(), *entry, show_.format);
    if (not text) {
      report(format_problem(text.error()));
      finish(CommandResult{.outcome = RunOutcome::failed});
      return;
    }
    finish(CommandResult{.outcome = RunOutcome::ok,
                         .standard_output = *std::move(text)});
  }

  StationsShow<P> show_;
  std::optional<std::filesystem::path> catalog_;
};

// ---- build ------------------------------------------------------------------

/// The catalog written to its file, or formatted for standard output; runs
/// on the writer queue. A stop before the write is interrupted (the io
/// writer itself takes no stop: a catalog is small).
template <io::CatalogProvider P>
Ending write_catalog(const io::Catalog<P>& catalog,
                     const std::variant<std::filesystem::path, ToStdout>& out,
                     RunOutcome ended, const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return Ending{.diagnostics = {},
                  .result = CommandResult{.outcome = RunOutcome::interrupted}};
  }
  const io::StationCatalog any{catalog};
  if (const auto* path = std::get_if<std::filesystem::path>(&out)) {
    auto written = io::write_station_catalog(*path, any);
    if (not written) {
      // A failed directory sync after the rename: the file is in place.
      return Ending{.diagnostics = {describe(written.error(), *path)},
                    .result = CommandResult{
                        .outcome = RunOutcome::failed,
                        .committed = io::target_replaced(written.error())}};
    }
    return Ending{.diagnostics = {},
                  .result = CommandResult{.outcome = ended, .committed = true}};
  }
  auto text = io::format_station_catalog(any);
  if (not text) {
    return Ending{.diagnostics = {format_problem(text.error())},
                  .result = CommandResult{.outcome = RunOutcome::failed}};
  }
  return Ending{.diagnostics = {},
                .result = CommandResult{.outcome = ended,
                                        .standard_output = *std::move(text)}};
}

template <io::CatalogProvider P>
class BuildSession final : public Session {
 public:
  BuildSession(RunContext context, StationsBuild build,
               NetworkRunOptions options,
               std::function<void(CommandResult)> done)
      : Session{std::move(context), std::move(done)},
        build_{std::move(build)},
        options_{std::move(options)} {}

  void begin() override {
    // Always lenient, whatever --partial says: a build without --partial
    // refuses an incomplete catalog after the fetch (on_catalog), so that
    // every request that failed (a station list, or a CO-OPS datums.json)
    // is reported, not only the first.
    providers::FetchOptions fetch_options = providers::catalog_options();
    fetch_options.priority = fetch::Priority::interactive;
    if (options_.timeout) {
      fetch_options.timeout =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              *options_.timeout);
    }
    pending_ = providers::keep(
        providers::CatalogBuilder{*ctx_.network}.fetch<P>(fetch_options), *this,
        [this](QFuture<providers::Result<io::Catalog<P>>> f) {
          on_catalog(providers::take_finished(f));
        });
  }

 private:
  void cancel_pending() override { pending_.cancel(); }

  void on_catalog(providers::Result<io::Catalog<P>> r) {
    if (not running()) {
      return;
    }
    const std::string_view provider = core::to_token(P::source);
    const Label label{.text = std::format("the {} station lists", provider),
                      .subject = std::string{provider}};
    if (not r) {
      report(failure_diagnostic(Severity::error, label, r.error()));
      finish(CommandResult{.outcome = RunOutcome::failed});
      return;
    }
    for (const Diagnostic& d : trail_warnings(label, r->trail)) {
      report(d);
    }
    const bool incomplete = not fetch::lost_units(r->trail).empty();
    if (incomplete and options_.strictness == fetch::Strictness::strict) {
      report(Diagnostic{.severity = Severity::error,
                        .code = "incomplete_catalog",
                        .message =
                            "some of the requests (station lists or "
                            "datums.json) failed (above): nothing written "
                            "(--partial writes what came)"});
      finish(CommandResult{.outcome = RunOutcome::failed});
      return;
    }
    const RunOutcome ended =
        incomplete ? RunOutcome::ok_partial : RunOutcome::ok;
    write_then([catalog = std::move(r->value), out = build_.output, ended,
                stop = ctx_.config->interrupted] {
      return write_catalog<P>(catalog, out, ended, stop);
    });
  }

  StationsBuild build_;
  NetworkRunOptions options_;
  providers::KeptChain pending_;
};

// ---- networks ---------------------------------------------------------------

class NetworksSession final : public Session {
 public:
  using Session::Session;

  void begin() override {
    std::string out;
    core::for_each_type(core::Networks{}, [&out]<class P>() {
      out += std::format("{} {}\n", network_word(P::source),
                         core::to_token(P::source));
    });
    finish(CommandResult{.outcome = RunOutcome::ok,
                         .standard_output = std::move(out)});
  }

 private:
  void cancel_pending() override {}
};

}  // namespace

std::unique_ptr<Session> stations_session(
    RunContext context, StationsCommand command,
    std::function<void(CommandResult)> done) {
  const auto catalog = command.network.catalog;
  return std::visit(
      core::Overloaded{
          [&]<io::CatalogProvider P>(
              StationsList<P>& list) -> std::unique_ptr<Session> {
            return std::make_unique<ListSession<P>>(
                std::move(context), std::move(list), catalog, std::move(done));
          },
          [&]<io::CatalogProvider P>(
              StationsShow<P>& show) -> std::unique_ptr<Session> {
            return std::make_unique<ShowSession<P>>(
                std::move(context), std::move(show), catalog, std::move(done));
          },
          [&](StationsBuild& build) -> std::unique_ptr<Session> {
            std::unique_ptr<Session> out;
            std::ignore = core::any_of_types(core::Networks{}, [&]<class P>() {
              if (P::source != build.network) {
                return false;
              }
              out = std::make_unique<BuildSession<P>>(
                  std::move(context), std::move(build), command.network,
                  std::move(done));
              return true;
            });
            return out;
          },
          [&](StationsNetworks) -> std::unique_ptr<Session> {
            return std::make_unique<NetworksSession>(std::move(context),
                                                     std::move(done));
          }},
      command.action);
}

}  // namespace mov::cli::qt::detail
