// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// metocean-data: the arguments, the terminal and the clock, handed to run().
// Built with the Qt layers (MOV_CLI_NETWORK), it also makes the one
// QCoreApplication, the network runner and the interrupt wake-up, points
// PROJ at the proj.db a package ships beside it, and runs every command from
// its event loop, which it exec()s once.

#include <chrono>
#include <cstddef>
#include <exception>
#include <format>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/cli/describe.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/run.hpp"
#include "mov/cli/terminal.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/stop_token.hpp"

#if defined(MOV_CLI_NETWORK)
#include <QCoreApplication>
#include <QDir>
#include <QString>
#include <QTimer>
#include <clocale>
#include <filesystem>
#include <memory>
#include <optional>
#include <system_error>

#include "mov/cli/qt/interrupt_wake.hpp"
#include "mov/cli/qt/runner.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/io/projection.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/qnam_transport.hpp"
#endif

namespace {

namespace cli = mov::cli;

/// A message main() prints itself, in the format the arguments ask for.
void report(cli::Severity severity, std::string_view code,
            std::string_view message, std::span<const std::string_view> args) {
  cli::terminal::write_stderr(
      cli::render(cli::Diagnostic{.severity = severity,
                                  .code = std::string{code},
                                  .message = cli::printable(message)},
                  cli::requested_diagnostics(args)));
}

cli::Services terminal_services() {
  return cli::Services{
      .write_stdout = cli::terminal::write_stdout,
      .write_stderr = cli::terminal::write_stderr,
      .interrupted = mov::core::StopToken{cli::terminal::interrupt_requested},
      .now =
          [] {
            return std::chrono::floor<std::chrono::seconds>(
                std::chrono::system_clock::now());
          },
  };
}

#if defined(MOV_CLI_NETWORK)

std::optional<std::string> usgs_key_from_environment() {
  if (not qEnvironmentVariableIsSet("MOV_USGS_API_KEY")) {
    return std::nullopt;
  }
  return qEnvironmentVariable("MOV_USGS_API_KEY").toStdString();
}

/// The proj.db a package ships: MOV_APP_PROJ_DATA_DIR relative to the
/// executable's directory, the same file the application uses
/// (mov::ui::configure_projection_data; docs/packaging.md, PROJ data). With
/// it, PROJ opens exactly that file (MOV_PROJ_DATA still overrides it);
/// without it (an unstaged build tree), PROJ keeps its own defaults.
void configure_packaged_projection_data() {
  const QDir dir{QCoreApplication::applicationDirPath() + u'/' +
                 QStringLiteral(MOV_APP_PROJ_DATA_DIR)};
  const std::filesystem::path path = dir.filesystemAbsolutePath();
  std::error_code ignored;
  if (std::filesystem::is_regular_file(path / "proj.db", ignored)) {
    mov::io::set_projection_data_dir(path);
  }
}

/// Every command from the event loop, which runs once.
int run_on_event_loop(int& argc, char** argv,
                      std::span<const std::string_view> args,
                      cli::Services services) {
  const QCoreApplication app{argc, argv};
  // QCoreApplication sets the C locale from the environment; numbers are
  // written and read in the C locale.
  static_cast<void>(std::setlocale(LC_NUMERIC, "C"));
  // The app's names, so the station catalog cache is the app's.
  QCoreApplication::setApplicationName(QStringLiteral(MOV_APP_NAME));
  QCoreApplication::setOrganizationName(QStringLiteral(MOV_APP_NAME));
  QCoreApplication::setOrganizationDomain(QStringLiteral(MOV_APP_DOMAIN));
  configure_packaged_projection_data();

  cli::qt::NetworkRunner runner{cli::qt::RunnerConfig{
      .network = {.cache_bytes = 0, .cache_entries = 0},
      .transport =
          [] { return std::make_unique<mov::providers::QnamTransport>(); },
      .cache_dir = mov::providers::CatalogStore::default_cache_dir(),
      .env_key = usgs_key_from_environment(),
      .interrupted = services.interrupted,
      .now = services.now}};
  auto wake = cli::qt::InterruptWake::make([&runner] { runner.interrupt(); });
  if (not wake) {
    report(cli::Severity::warning, "interrupt_handler",
           std::format("cannot wake the event loop on an interrupt ({}); "
                       "Ctrl-C waits for the requests in flight",
                       wake.error().message()),
           args);
  }
  services.start_network = runner.starter();

  int code = cli::exit_code(cli::RunOutcome::failed);
  QTimer::singleShot(0, &runner, [&] {
    cli::start(args, services, [&code](int c) {
      code = c;
      QCoreApplication::exit(c);
    });
  });
  static_cast<void>(QCoreApplication::exec());
  return code;
}

#endif

}  // namespace

int main(int argc, char* argv[]) {
  std::vector<std::string_view> args;
  try {
    if (argc > 1) {
      args = std::ranges::to<std::vector<std::string_view>>(
          std::span{argv, static_cast<std::size_t>(argc)}.subspan(1));
    }
    if (const auto installed = cli::terminal::install_handlers();
        not installed) {
      report(cli::Severity::warning, "interrupt_handler",
             std::format("cannot install the interrupt handler ({}); "
                         "Ctrl-C ends the program at once",
                         installed.error().message()),
             args);
    }
#if defined(MOV_CLI_NETWORK)
    return run_on_event_loop(argc, argv, args, terminal_services());
#else
    return cli::run(args, terminal_services());
#endif
  } catch (const std::exception& e) {
    report(cli::Severity::error, "internal", e.what(), args);
  } catch (...) {
    report(cli::Severity::error, "internal", "unknown exception", args);
  }
  return cli::exit_code(cli::RunOutcome::failed);
}
