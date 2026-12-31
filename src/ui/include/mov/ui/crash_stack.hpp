// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

namespace mov::ui {

/// From here on, a crash of the process first prints its place to stderr: the
/// exception, and the functions called at that moment, each as its module and
/// the offset in it, with name, file and line where symbols are found (in
/// _NT_SYMBOL_PATH, or beside the module). The process then ends as it would
/// have.
///
/// For the self-tests, whose output is all that is seen of a run on a build
/// machine. Windows only, since elsewhere a shell or a debugger tells more
/// without help: it does nothing there.
void print_stack_of_crash();

}  // namespace mov::ui
