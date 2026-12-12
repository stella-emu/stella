# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project

Stella is an Atari 2600 VCS emulator written in C++23, targeting Linux, macOS, and Windows via SDL3.

## Build System

Uses a custom shell configure script + GNU Make (not CMake or autotools). Build flags:

```bash
make DEBUG=1         # Debug build with symbols and _GLIBCXX_DEBUG
make RELEASE=1       # Release build with LTO (-flto=auto)
make USE_FULL_WARNINGS=1  # Enable -Weverything (clang only)
```

Object files go to `out/` (or `$STELLA_BUILD_ROOT/stella-out`). `src/emucore/M6502.ins` is generated from `src/emucore/M6502.m4` via `m4`; edit the `.m4`, not the `.ins`.

## GUI

New dialogs use the relative layout engine (`src/gui/Layout.*`) via a create-only constructor plus a `layout()` override — see [src/gui/DIALOGS.md](src/gui/DIALOGS.md) for the full guide. The layout rules for `src/gui/` and `src/debugger/gui/` live in each directory's own `CLAUDE.md`; read it before designing a change there.

## Code Conventions

- Tabs for indentation (width 2 per VSCode config)
- New devices/cartridges must register with `System::resetDevice` and implement `peek`/`poke`
