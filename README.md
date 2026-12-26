# Krust Compiler (`krustc`)

**Krust** is a minimalist Rust × C hybrid systems programming language designed for direct, zero-overhead C and POSIX interoperability. Its compiler (`krustc`) follows a modern, layered **Clang-inspired architecture** backed by **LLVM 23** to emit native binaries.

## Documentation

Start at the [documentation index](file:///var/home/nkhoi/Projects/Krust/docs/README.md):

- [Getting Started & User Guide](file:///var/home/nkhoi/Projects/Krust/docs/getting_started.md) — build instructions, first program, `libstd/`, multi-file projects, SDL3 games, and testing.
- [Language Guide](file:///var/home/nkhoi/Projects/Krust/docs/language_guide.md) — complete language manual (types, pointers, `struct`/`union`/`enum`, `impl`, `match`, generics, `va_list`, idioms).
- [C Interoperability & ABI Guide](file:///var/home/nkhoi/Projects/Krust/docs/c_interop_and_abi.md) — FFI, C ABI classification (`byval`/`sret`), `va_list` lowering, callbacks, and multi-language builds.
- [CLI & Diagnostics Reference](file:///var/home/nkhoi/Projects/Krust/docs/cli_and_diagnostics.md) — every `krustc` option and diagnostic code (`E0001`–`E0506`, `W0333`–`W0341`).
- [Compiler Architecture](file:///var/home/nkhoi/Projects/Krust/docs/architecture.md) — Clang-style library DAG, Sema passes, LLVM 23 backend, and extension guide.
- [Formal EBNF Grammar](file:///var/home/nkhoi/Projects/Krust/docs/grammar.ebnf) — ISO/IEC 14977-style grammar specification.
- [Standard Library (`libstd/`)](file:///var/home/nkhoi/Projects/Krust/libstd/README.md) — C99/C11, POSIX.1-2017, Linux glibc, and SDL3 bindings.

## Prerequisites

- CMake ≥ 3.20 and Ninja (falls back to Make if Ninja is unavailable)
- C++20 compiler (`g++` or `clang++`)
- LLVM 23 development package (`llvm-config --cmakedir`)
- `clang` or `cc` (used as the system linker and for C ABI interop tests)
- Python 3 (runs the E2E, diagnostics, LLVM IR, and example smoke suites)
- SDL3 development library *(optional, only required to build `examples/snake.kr`, `examples/tetris.kr`, `examples/pong.kr`, `examples/breakout.kr`, and `tests/e2e/sdl3_abi_layout.kr`)*

## Quick Build & Test

```bash
# Configure (Release), build, and run all 5 CTest suites
./build_and_test.sh

# Useful options
./build_and_test.sh --clean              # Remove build/ before configuring
./build_and_test.sh --debug              # Build in Debug mode
./build_and_test.sh --no-test            # Build only, skip tests
./build_and_test.sh --suite e2e_tests    # Run a single suite verbosely
```

Or invoke CMake and CTest directly:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

Test suites: `unit_tests`, `e2e_tests`, `diagnostic_tests`, `llvm_ir_tests`, and `examples_smoke` (**90 checks total**: 23 unit, 30 E2E, 25 diagnostics, 5 LLVM IR, 7 examples).

## Quick Usage

```bash
# Compile and link a native executable
./build/krustc examples/posix_demo.kr -o posix_demo

# Use libstd/ (C99/C11 + POSIX.1-2017 + Linux glibc)
# In source: import "std.kr";  (or e.g. import "libc/stdio.kr";)
./build/krustc app.kr -I libstd -O2 -o app

# Optimization levels: -O0, -O1, -O2, -O3, -Os, -Oz
./build/krustc examples/generics_and_match.kr -O2 -o demo

# Inspect individual compiler pipeline stages
./build/krustc examples/posix_demo.kr --emit=tokens
./build/krustc examples/posix_demo.kr --emit=ast
./build/krustc examples/posix_demo.kr --emit=sema
./build/krustc examples/posix_demo.kr --emit=llvm-ir -O2
./build/krustc examples/posix_demo.kr --emit=asm -o posix_demo.s
./build/krustc examples/posix_demo.kr -c -o posix_demo.o

# Play the SDL3 example games (auto-links libSDL3)
./build/krustc examples/snake.kr -O2 -o snake && ./snake
./build/krustc examples/tetris.kr -O2 -o tetris && ./tetris
./build/krustc examples/pong.kr -O2 -o pong && ./pong
./build/krustc examples/breakout.kr -O2 -o breakout && ./breakout

# Multi-file build and linking against C objects / libraries
./build/krustc main.kr helper.o -lm -o app
```

## Project Layout

```text
build_and_test.sh  Convenience script to configure, build, and run tests
CMakeLists.txt     CMake build definition (layered static libs + CTest)
include/krust/     Public headers (Basic, Lex, AST, Parse, Sema, CodeGen, Frontend, Driver)
lib/               Implementations for each static library
libstd/            C (libc/), POSIX & Linux (posix/), umbrella std.kr, and sdl3.kr
tools/krustc/      CLI entry point
docs/              User guides, language manual, ABI guide, architecture, EBNF grammar
examples/          posix_demo, bitfield_and_fam, generics_and_match, snake, tetris, pong, breakout
tests/             C++ unit tests, E2E + C ABI interop + libstd, LLVM IR, Diagnostics
```
