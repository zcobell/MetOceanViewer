// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Windows counterpart of epipe.sh: metocean-data writing into a pipe
// whose reader leaves early. It must end quietly with exit code 0 (the CRT
// reports the closed pipe as ERROR_NO_DATA, which terminal.cpp maps to
// EPIPE), not with an error.
//
//   windows_pipe_reader <metocean-data.exe> <scratch dir>
//
// Exit code 0 on success, 1 on a failed check, 2 on a setup error.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN  // NOLINT(cppcoreguidelines-macro-usage)
#endif
#ifndef NOMINMAX
#define NOMINMAX  // NOLINT(cppcoreguidelines-macro-usage)
#endif
#include <windows.h>

#include <array>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <system_error>

namespace {

/// Ten stations of a day of minutes: about 1 MB of CSV, far beyond what a
/// pipe buffers, so the writer is still writing when the reader leaves.
void write_input(const std::filesystem::path& path) {
  std::ofstream out{path, std::ios::binary};
  out << "% IMEDS generic format\n% year month day hour min sec value\n"
         "MetOceanViewer    UTC    none    unknown\n";
  for (int s = 1; s <= 10; ++s) {
    out << std::format("S{}    30.0    -90.0\n", s);
    for (int m = 0; m < 1440; ++m) {
      out << std::format("2020 01 01 {:02} {:02} 00 {:.3f}\n", m / 60, m % 60,
                         m / 1000.0);
    }
  }
}

int fail(const char* what) {
  std::fprintf(stderr, "windows_pipe_reader: %s (error %lu)\n", what,
               GetLastError());
  return 2;
}

}  // namespace

int main(int argc, char* argv[]) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: windows_pipe_reader CLI SCRATCH\n");
    return 2;
  }
  const std::filesystem::path cli{argv[1]};
  const std::filesystem::path scratch{argv[2]};
  std::filesystem::create_directories(scratch);
  const std::filesystem::path input = scratch / "big.imeds";
  const std::filesystem::path err_path = scratch / "stderr.txt";
  write_input(input);

  SECURITY_ATTRIBUTES inherit{.nLength = sizeof(SECURITY_ATTRIBUTES),
                              .lpSecurityDescriptor = nullptr,
                              .bInheritHandle = TRUE};
  HANDLE read_end = nullptr;
  HANDLE write_end = nullptr;
  if (CreatePipe(&read_end, &write_end, &inherit, 0) == 0) {
    return fail("CreatePipe");
  }
  SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
  HANDLE err =
      CreateFileW(err_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit,
                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (err == INVALID_HANDLE_VALUE) {
    return fail("CreateFileW");
  }

  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  startup.hStdOutput = write_end;
  startup.hStdError = err;
  std::wstring command =
      std::format(LR"("{}" convert "{}" -o - --format csv --quiet)",
                  cli.wstring(), input.wstring());
  PROCESS_INFORMATION process{};
  if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0,
                     nullptr, nullptr, &startup, &process) == 0) {
    return fail("CreateProcessW");
  }
  CloseHandle(write_end);
  CloseHandle(err);

  // Read a little, then leave.
  std::array<char, 100> buffer{};
  DWORD got = 0;
  ReadFile(read_end, buffer.data(), static_cast<DWORD>(buffer.size()), &got,
           nullptr);
  CloseHandle(read_end);

  constexpr DWORD timeout_ms = 60000;
  if (WaitForSingleObject(process.hProcess, timeout_ms) != WAIT_OBJECT_0) {
    TerminateProcess(process.hProcess, 1);
    return fail("metocean-data did not finish");
  }
  DWORD code = 0;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);

  std::error_code ec;
  const auto err_size = std::filesystem::file_size(err_path, ec);
  if (code != 0 or ec or err_size != 0) {
    std::fprintf(stderr,
                 "windows_pipe_reader: exit code %lu (expected 0), %llu bytes "
                 "on standard error (see %s)\n",
                 code, static_cast<unsigned long long>(err_size),
                 err_path.string().c_str());
    return 1;
  }
  return 0;
}
