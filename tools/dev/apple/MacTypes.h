// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Names that Apple's <MacTypes.h> puts into the global namespace of every file
// that comes to include it, through Qt or Catch2 for one.
// tools/check_platform_compile.py has each file begin with these, so a name of
// ours that they break shows on Linux.

#define pascal

enum {
  normal = 0,
  bold = 1,
  italic = 2,
  underline = 4,
  outline = 8,
  shadow = 16,
  condense = 32,
  extend = 64
};

typedef unsigned char Byte;
typedef signed char SignedByte;
typedef unsigned char Style;
typedef unsigned char Boolean;
typedef char* Ptr;
typedef Ptr* Handle;
typedef int Fixed;
struct Point {
  short v;
  short h;
};
struct Rect {
  short top;
  short left;
  short bottom;
  short right;
};
