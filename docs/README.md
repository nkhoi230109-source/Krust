# Krust Documentation

Welcome to the **Krust** documentation. Use the guide below to jump straight to what you need.

## Reading Order

1. **[Getting Started & User Guide](file:///var/home/nkhoi/Projects/Krust/docs/getting_started.md)** — Install prerequisites, build `krustc`, write and compile your first program, use `libstd/`, organize multi-file projects, build the SDL3 games, and run the test suite.
2. **[Language Guide](file:///var/home/nkhoi/Projects/Krust/docs/language_guide.md)** — Full tutorial and reference for Krust syntax, raw identifiers (`r#...`), mutability, pointers, nullable `FnPtr`, opaque/anonymous records, field alignment attributes, `impl`, `match`, generics, monomorphization, `va_list`, and systems idioms (bitfields & flexible array members).
3. **[C Interoperability & ABI Guide](file:///var/home/nkhoi/Projects/Krust/docs/c_interop_and_abi.md)** — Binding C headers, calling conventions, `#[link]`, `#[export_name]`, opaque handles, anonymous records, field alignment rules, x86_64 SysV & Win64 ABI classification, `va_list` lowering, and callbacks.
4. **[CLI & Diagnostics Reference](file:///var/home/nkhoi/Projects/Krust/docs/cli_and_diagnostics.md)** — Every `krustc` flag, pipeline emission stage, common build recipes, and the full catalog of error/warning codes (`E0001`–`E0506`, `W0333`–`W0341`).
5. **[Compiler Architecture](file:///var/home/nkhoi/Projects/Krust/docs/architecture.md)** — Layered Clang-style design, library dependency DAG, Sema passes, LLVM 23 integration, and how to extend `krustc`.
6. **[Formal EBNF Grammar](file:///var/home/nkhoi/Projects/Krust/docs/grammar.ebnf)** — ISO/IEC 14977-style formal grammar for Krust.

## Standard Library & Examples

- **[`libstd/` Reference](file:///var/home/nkhoi/Projects/Krust/libstd/README.md)** — Complete module table for standard C (`libc/`), POSIX.1-2017 & Linux (`posix/`), `std.kr`, and `sdl3.kr`.
- **Examples** in [`examples/`](file:///var/home/nkhoi/Projects/Krust/examples):
  - [`posix_demo.kr`](file:///var/home/nkhoi/Projects/Krust/examples/posix_demo.kr) — POSIX syscalls, `RingBuffer<T, const N: usize>`, `va_list`, `errno`, and TLS.
  - [`bitfield_and_fam.kr`](file:///var/home/nkhoi/Projects/Krust/examples/bitfield_and_fam.kr) — Idiomatic bitfields and flexible array members (FAM).
  - [`generics_and_match.kr`](file:///var/home/nkhoi/Projects/Krust/examples/generics_and_match.kr) — Generic structs/functions, `impl`, and exhaustive `match`.
  - [`snake.kr`](file:///var/home/nkhoi/Projects/Krust/examples/snake.kr) — Complete Snake game built with SDL3.
  - [`tetris.kr`](file:///var/home/nkhoi/Projects/Krust/examples/tetris.kr) — Complete Tetris game built with SDL3 (7-bag, ghost piece, wall kicks, hold/next).
  - [`pong.kr`](file:///var/home/nkhoi/Projects/Krust/examples/pong.kr) — Two-player Pong game built with SDL3.
  - [`breakout.kr`](file:///var/home/nkhoi/Projects/Krust/examples/breakout.kr) — Breakout brick-breaker game built with SDL3.
