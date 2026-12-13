// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/qt/runner.hpp"

#include <QFuture>
#include <QObject>
#include <QtConcurrent/QtConcurrentRun>
#include <array>
#include <chrono>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/describe.hpp"
#include "mov/cli/key_file.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/qt/recording_transport.hpp"
#include "mov/cli/run.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/describe.hpp"
#include "mov/providers/network.hpp"
#include "session.hpp"

namespace mov::cli::qt {

namespace {

using detail::RunContext;

std::string key_file_problem(const KeyFileError& error) {
  switch (error.code) {
    case KeyFileErrc::cannot_read:
      return std::format("a file it can read ({})", error.error.message());
    case KeyFileErrc::not_regular:
      return "a regular file";
    case KeyFileErrc::too_large:
      return std::format("a file of at most {} bytes", max_key_file_bytes);
    case KeyFileErrc::readable_by_others:
      break;
  }
  return "a file only its owner can read (chmod 600)";
}

constexpr std::string_view key_shape =
    "an API key: 1 to 128 printable ASCII characters";

using Key = std::optional<providers::ApiKey>;

/// The key of the run: --api-key-file, else MOV_USGS_API_KEY for USGS. No
/// message names the key itself.
std::expected<Key, UsageError> key_of(const NetworkRunOptions& options,
                                      bool usgs,
                                      const std::optional<std::string>& env,
                                      HelpTopic topic) {
  if (options.api_key_file) {
    const auto& file = *options.api_key_file;
    auto text = read_key_file(file);
    if (not text) {
      return std::unexpected{
          UsageError{.code = UsageErrc::bad_value,
                     .subject = "--api-key-file",
                     .expected = key_file_problem(text.error()),
                     .value = printable_path(file),
                     .topic = topic}};
    }
    auto key = providers::ApiKey::make(*text);
    if (not key) {
      return std::unexpected{UsageError{.code = UsageErrc::bad_value,
                                        .subject = "--api-key-file",
                                        .expected = std::string{key_shape},
                                        .value = printable_path(file),
                                        .topic = topic}};
    }
    return Key{*std::move(key)};
  }
  if (not usgs or not env) {
    return Key{};
  }
  auto key = providers::ApiKey::make(*env);
  if (not key) {
    return std::unexpected{UsageError{.code = UsageErrc::bad_value,
                                      .subject = "MOV_USGS_API_KEY",
                                      .expected = std::string{key_shape},
                                      .value = "(not shown)",
                                      .topic = topic}};
  }
  return Key{*std::move(key)};
}

struct Shape {
  const NetworkRunOptions* options;
  bool usgs;
  HelpTopic topic;
};

Shape shape_of(const NetworkAction& action) {
  return std::visit(
      core::Overloaded{
          [](const FetchCommand& f) {
            return Shape{.options = &f.network,
                         .usgs = std::holds_alternative<UsgsFetch>(f.target),
                         .topic = HelpTopic::fetch};
          },
          [](const StationsCommand& s) {
            const auto* build = std::get_if<StationsBuild>(&s.action);
            return Shape{.options = &s.network,
                         .usgs = build != nullptr and
                                 build->provider == ProviderName::usgs,
                         .topic = HelpTopic::stations};
          }},
      action);
}

constexpr std::array<std::string_view, 6> fetch_warning_tokens{
    "fetch.unit_failed", "fetch.chain_stopped", "fetch.partly_absent",
    "fetch.retried",     "fetch.cooled_down",   "fetch.fell_back"};
static_assert(std::variant_size_v<fetch::FetchWarning> ==
              fetch_warning_tokens.size());

std::string warning_code(const fetch::Warning& warning) {
  return std::visit(
      core::Overloaded{
          [](const io::Warning& w) { return describe(w, {}).code; },
          [](const fetch::FetchWarning& w) {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-constant-array-index)
            return std::string{fetch_warning_tokens[w.index()]};
          }},
      warning);
}

core::Time clock_of(const RunnerConfig& config) {
  return config.network.clock_start.value_or(
      core::Time{std::chrono::floor<std::chrono::milliseconds>(
          std::chrono::system_clock::now())});
}

std::string generated(const io::CatalogHeader& header) {
  return std::format("{:%F}",
                     std::chrono::floor<std::chrono::days>(header.generated));
}

}  // namespace

// ---- the runner -------------------------------------------------------------

NetworkRunner::NetworkRunner(RunnerConfig config, QObject* parent)
    : QObject{parent}, config_{std::move(config)} {
  writer_.setMaxThreadCount(1);
}

// The members go in reverse order: the session (its futures), the
// network (its jobs), then the writer pool, whose destructor lets a write
// in progress finish (it stops on the flag) and captures nothing of ours.
NetworkRunner::~NetworkRunner() = default;

void NetworkRunner::start(const NetworkAction& action, const Reporter& reporter,
                          std::function<void(CommandResult)> done) {
  // A Ctrl-C before the run started (before the wake-up was armed, or
  // while the start was queued) is not lost.
  if (config_.interrupted.stop_requested()) {
    done(CommandResult{.outcome = RunOutcome::interrupted});
    return;
  }
  const Shape shape = shape_of(action);
  const auto usage = [&](const UsageError& e) {
    reporter.report(describe(e));
    done(CommandResult{.outcome = RunOutcome::usage});
  };
  auto key = key_of(*shape.options, shape.usgs, config_.env_key, shape.topic);
  if (not key) {
    usage(key.error());
    return;
  }
  const auto& cassette = shape.options->record_cassette;
  if (cassette and *key) {
    usage(UsageError{
        .code = UsageErrc::not_applicable,
        .subject = "--record-cassette",
        .expected = "the recorder records no API key: unset MOV_USGS_API_KEY "
                    "and leave out --api-key-file",
        .topic = shape.topic});
    return;
  }
  RunContext context{.network = nullptr,
                     .config = &config_,
                     .reporter = &reporter,
                     .writer = &writer_};
  std::unique_ptr<providers::Transport> transport = config_.transport();
  if (cassette) {
    context.recording = std::make_shared<Recording>();
    context.cassette_dir = *cassette;
    transport = std::make_unique<RecordingTransport>(std::move(transport),
                                                     context.recording);
  }
  session_.reset();
  network_ = std::make_unique<providers::Network>(config_.network,
                                                  std::move(transport));
  context.has_key = key->has_value();
  network_->set_usgs_key(*std::move(key));
  context.network = network_.get();
  session_ =
      std::visit(core::Overloaded{[&](const FetchCommand& f) {
                                    return detail::fetch_session(
                                        std::move(context), f, std::move(done));
                                  },
                                  [&](const StationsCommand& s) {
                                    return detail::stations_session(
                                        std::move(context), s, std::move(done));
                                  }},
                 action);
  session_->begin();
}

void NetworkRunner::interrupt() {
  if (session_) {
    session_->interrupt();
  }
}

StartNetwork NetworkRunner::starter() {
  return [this](const NetworkAction& action, const Reporter& reporter,
                std::function<void(CommandResult)> done) {
    start(action, reporter, std::move(done));
  };
}

// ---- sessions ---------------------------------------------------------------

namespace detail {

void Session::finish(CommandResult result) {
  if (finished_) {
    return;
  }
  finished_ = true;
  if (not ctx_.recording) {
    deliver(std::move(result));
    return;
  }
  // Exchanges already queued still complete after this: closed keeps them
  // out, and the writer gets its own copy (the bodies are shared, not
  // copied), so nothing the main thread does touches what it reads.
  ctx_.recording->closed = true;
  const bool save =
      result.outcome != RunOutcome::interrupted and
      result.outcome != RunOutcome::usage and
      (not ctx_.recording->exchanges.empty() or ctx_.recording->refused_key);
  if (not save) {
    deliver(std::move(result));
    return;
  }
  QtConcurrent::run(ctx_.writer,
                    [dir = *ctx_.cassette_dir, recording = *ctx_.recording] {
                      return save_cassette(dir, recording);
                    })
      .then(this, [this, result = std::move(result)](
                      std::expected<void, SaveError> saved) mutable {
        if (not saved) {
          report(std::visit(
              core::Overloaded{
                  [&](SaveErrc code) {
                    return Diagnostic{
                        .severity = Severity::error,
                        .code = "cassette",
                        .message =
                            code == SaveErrc::names_key
                                ? "the recording names an API key: not saved"
                                : "the cassette directory's name is not "
                                  "[a-z0-9_]+: not saved",
                        .subject = printable_path(*ctx_.cassette_dir)};
                  },
                  [&](const io::Error& e) {
                    return describe(e, *ctx_.cassette_dir);
                  }},
              saved.error()));
          result.outcome = join(result.outcome, RunOutcome::failed);
        }
        deliver(std::move(result));
      });
}

void Session::deliver(CommandResult result) {
  // `done` may destroy this session (a new start): move it out first.
  auto done = std::move(done_);
  done(std::move(result));
}

void Session::usage(const UsageError& error) {
  report(describe(error));
  finish(CommandResult{.outcome = RunOutcome::usage});
}

template <io::CatalogProvider P>
QFuture<CatalogLoad<P>> load_catalog(
    QObject* receiver, const RunContext& context,
    const std::optional<std::filesystem::path>& file) {
  const core::Time now = clock_of(*context.config);
  if (file) {
    return QtConcurrent::run(
        [file = *file, now,
         stop = context.config->interrupted]() -> CatalogLoad<P> {
          auto read =
              io::read_station_catalog(file, now, io::ReadContext{.stop = stop})
                  .and_then([](io::Read<io::StationCatalog> r) {
                    return io::catalog_of<P>(std::move(r));
                  });
          if (not read) {
            return std::unexpected{describe(read.error(), file)};
          }
          std::vector<Diagnostic> warnings;
          for (const io::Warning& w : read->warnings) {
            warnings.push_back(describe(w, file));
          }
          return CatalogInUse<P>{
              .catalog = std::move(read->value),
              .name = std::format("the catalog {}", printable_path(file)),
              .warnings = std::move(warnings)};
        });
  }
  const providers::CatalogStore store{*context.network,
                                      context.config->cache_dir};
  return store.load<P>().then(
      receiver,
      [path = store.cache_path<P>()](
          std::expected<providers::Loaded<P>, io::Error> loaded)
          -> CatalogLoad<P> {
        if (not loaded) {
          return std::unexpected{describe(loaded.error(), path)};
        }
        std::vector<Diagnostic> warnings;
        for (const io::Warning& w : loaded->warnings) {
          warnings.push_back(describe(w, path));
        }
        if (loaded->cache_error) {
          Diagnostic d = describe(*loaded->cache_error, path);
          d.severity = Severity::warning;
          warnings.push_back(std::move(d));
        }
        const bool snapshot =
            loaded->chosen.origin == io::CatalogOrigin::snapshot;
        std::string name =
            std::format("the {} station catalog (generated {})",
                        snapshot ? "compiled-in" : "cached",
                        generated(loaded->chosen.catalog.header()));
        return CatalogInUse<P>{.catalog = std::move(loaded->chosen.catalog),
                               .name = std::move(name),
                               .warnings = std::move(warnings)};
      });
}

template QFuture<CatalogLoad<core::provider::Coops>> load_catalog(
    QObject*, const RunContext&, const std::optional<std::filesystem::path>&);
template QFuture<CatalogLoad<core::provider::Usgs>> load_catalog(
    QObject*, const RunContext&, const std::optional<std::filesystem::path>&);
template QFuture<CatalogLoad<core::provider::Ndbc>> load_catalog(
    QObject*, const RunContext&, const std::optional<std::filesystem::path>&);

Diagnostic failure_diagnostic(Severity severity, const Label& label,
                              const fetch::Failure& failure) {
  return Diagnostic{.severity = severity,
                    .code = std::string{token(failure.error)},
                    .message = std::format("{}: {}", label.text,
                                           providers::describe(failure)),
                    .subject = label.subject};
}

std::vector<Diagnostic> trail_warnings(const Label& label,
                                       const fetch::Trail& trail) {
  std::vector<Diagnostic> out;
  out.reserve(trail.warnings.size());
  for (const fetch::Warning& w : trail.warnings) {
    out.push_back(Diagnostic{
        .severity = Severity::warning,
        .code = warning_code(w),
        .message = std::format("{}: {}", label.text, providers::describe(w)),
        .subject = label.subject});
  }
  return out;
}

Label station_label(std::string_view station) {
  return Label{.text = std::format("station {}", station),
               .subject = std::string{station}};
}

Diagnostic station_diagnostic(Severity severity, std::string_view station,
                              const fetch::Failure& failure) {
  return failure_diagnostic(severity, station_label(station), failure);
}

std::vector<Diagnostic> station_warnings(std::string_view station,
                                         const fetch::Trail& trail) {
  return trail_warnings(station_label(station), trail);
}

bool lost_units(const fetch::Trail& trail) noexcept {
  return std::ranges::any_of(trail.warnings, [](const fetch::Warning& w) {
    const auto* f = std::get_if<fetch::FetchWarning>(&w);
    return f != nullptr and (std::holds_alternative<fetch::UnitFailed>(*f) or
                             std::holds_alternative<fetch::ChainStopped>(*f));
  });
}

}  // namespace detail

}  // namespace mov::cli::qt
