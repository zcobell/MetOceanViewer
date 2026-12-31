// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/crash_stack.hpp"

#if defined(_WIN32) and defined(_M_X64)

#ifndef NOMINMAX
#define NOMINMAX
#endif
// Before dbghelp.h, which needs its types.
#include <windows.h>
//
#include <dbghelp.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace mov::ui {

namespace {

// Everything below runs in a process that has crashed: no allocation, and
// nothing of the C++ library that may take a lock but stderr itself.

constexpr int most_frames = 64;
constexpr std::size_t longest_name = 512;

void print_module(DWORD64 address) {
  HMODULE module = nullptr;
  std::array<char, MAX_PATH> path{};
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCSTR>(address), &module) == 0 or
      GetModuleFileNameA(module, path.data(),
                         static_cast<DWORD>(path.size() - 1)) == 0) {
    std::fprintf(stderr, "0x%016llx", address);
    return;
  }
  const char* const slash = std::strrchr(path.data(), '\\');
  std::fprintf(stderr, "%s+0x%llx", slash == nullptr ? path.data() : slash + 1,
               address - reinterpret_cast<DWORD64>(module));
}

void print_symbol(HANDLE process, DWORD64 address) {
  alignas(SYMBOL_INFO) std::array<std::byte, sizeof(SYMBOL_INFO) + longest_name>
      storage{};
  auto* const symbol = reinterpret_cast<SYMBOL_INFO*>(storage.data());
  symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
  symbol->MaxNameLen = static_cast<ULONG>(longest_name);
  DWORD64 into_function = 0;
  if (SymFromAddr(process, address, &into_function, symbol) != 0) {
    std::fprintf(stderr, " %s+0x%llx", &symbol->Name[0], into_function);
  }
  IMAGEHLP_LINE64 line{};
  line.SizeOfStruct = sizeof(line);
  DWORD into_line = 0;
  if (SymGetLineFromAddr64(process, address, &into_line, &line) != 0) {
    std::fprintf(stderr, " (%s:%lu)", line.FileName, line.LineNumber);
  }
}

LONG WINAPI print_stack(EXCEPTION_POINTERS* raised) {
  // A crash in here would come back to here.
  SetUnhandledExceptionFilter(nullptr);
  const HANDLE process = GetCurrentProcess();
  std::fprintf(stderr, "crash: exception 0x%08lx, reading or writing 0x%llx\n",
               raised->ExceptionRecord->ExceptionCode,
               raised->ExceptionRecord->NumberParameters > 1
                   ? raised->ExceptionRecord->ExceptionInformation[1]
                   : 0ULL);
  std::fflush(stderr);
  SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
  SymInitialize(process, nullptr, TRUE);

  // The walk changes it.
  CONTEXT context = *raised->ContextRecord;
  STACKFRAME64 frame{};
  frame.AddrPC = {.Offset = context.Rip, .Segment = 0, .Mode = AddrModeFlat};
  frame.AddrFrame = {.Offset = context.Rbp, .Segment = 0, .Mode = AddrModeFlat};
  frame.AddrStack = {.Offset = context.Rsp, .Segment = 0, .Mode = AddrModeFlat};
  for (int i = 0; i < most_frames; ++i) {
    if (StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(),
                    &frame, &context, nullptr, SymFunctionTableAccess64,
                    SymGetModuleBase64, nullptr) == 0 or
        frame.AddrPC.Offset == 0) {
      break;
    }
    // The callers' addresses are those they return to, one instruction on.
    const DWORD64 address = frame.AddrPC.Offset - (i == 0 ? 0 : 1);
    std::fprintf(stderr, "crash: #%d ", i);
    print_module(address);
    print_symbol(process, address);
    std::fputc('\n', stderr);
    std::fflush(stderr);
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void print_stack_of_crash() { SetUnhandledExceptionFilter(&print_stack); }

}  // namespace mov::ui

#else

namespace mov::ui {

void print_stack_of_crash() {}

}  // namespace mov::ui

#endif
