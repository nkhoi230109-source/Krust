# Getting Started & User Guide

This guide walks you through building `krustc`, compiling your first Krust program, using `libstd/`, organizing multi-file projects, running the SDL3 games, and executing the test suites.

---

## 1. Prerequisites

| Tool | Minimum / Tested | Purpose |
| :--- | :--- | :--- |
| CMake | ≥ 3.20 | Build system generation |
| Ninja or Make | Ninja preferred | Parallel builds |
| C++20 compiler | GCC 16 / Clang 23 | Building `krustc` |
| LLVM dev package | LLVM 23.1.8 | IR verification, optimization (`PassBuilder`), and native codegen |
| `clang` or `cc` | System default | Linking native executables and compiling C interop helpers |
| Python 3 | Python 3.x | Running E2E, diagnostics, LLVM IR, and example smoke suites |
| SDL3 *(optional)* | SDL 3.4.22 | Building `examples/snake.kr`, `examples/tetris.kr`, `examples/pong.kr`, `examples/breakout.kr`, and `tests/e2e/sdl3_abi_layout.kr` |

Verify LLVM is discoverable:

```bash
llvm-config --version --cmakedir
```

`CMakeLists.txt` automatically checks `/usr/lib64/llvm23/lib64/cmake/llvm` if `LLVM_DIR` is not set. To use another LLVM installation, pass `-DLLVM_DIR=/path/to/cmake/llvm`.

---

## 2. Building `krustc` & Running Tests

### Option A: One-command script (recommended)

```bash
# Release build + all 5 CTest suites
./build_and_test.sh

# Clean rebuild from scratch
./build_and_test.sh --clean

# Debug build
./build_and_test.sh --debug

# Build only (skip tests)
./build_and_test.sh --no-test

# Run a single test suite verbosely
./build_and_test.sh --suite e2e_tests
```

### Option B: Manual CMake & CTest

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The resulting compiler binary lives at `./build/krustc`.

### Test Suites

| CTest Suite | What It Verifies |
| :--- | :--- |
| `unit_tests` | 23 C++ unit tests for `Lexer`, `Parser`, `LayoutCalculator`, `Sema`, `TypeUnifier`, `ConstEval`, `TargetABI` (SysV + Win64), and LLVM IR verification/optimization. |
| `e2e_tests` | 30 checks (15 programs × `-O0` / `-O2`) covering C ABI interop, SysV ABI stress tests, P0 FFI features (opaque records, raw identifiers, nullable `FnPtr`, anonymous nested records, field alignment, direct field calls), variadic `va_arg`, generics, multi-file `import`, all `libstd/` bindings, and ABI layout checks (`48/48` glibc + `21/21` SDL3). |
| `diagnostic_tests` | 25 negative/warning tests verifying expected codes (`E0108`, `E0207`–`E0209`, `E0215`, `E0301`, `E0306`, `E0310`–`E0315`, `E0319`, `E0322`, `E0324`, `E0325`, `E0335`, `E0336`, `W0333`). |
| `llvm_ir_tests` | 5 IR checks verifying linkage/TLS attributes, deterministic monomorphization mangling, opaque declarations, `switch` lowering & array repeat loops, and SysV `va_list` intrinsics. |
| `examples_smoke` | Compiles and runs all 7 `.kr` files in `examples/` (running `snake.kr`, `tetris.kr`, `pong.kr`, and `breakout.kr` headlessly with `SDL_VIDEODRIVER=dummy --frames 8`). |

---

## 3. Your First Krust Program

Create `hello.kr`:

```krust
#[link("c")]
extern "C" {
    fn printf(fmt: const *u8, ...) -> i32;
}

fn add(a: i32, b: i32) -> i32 {
    a + b
}

fn main() -> i32 {
    let result = add(19, 23);
    printf(c"Hello from Krust! 19 + 23 = %d\n", result);
    0
}
```

Compile and run:

```bash
./build/krustc hello.kr -O2 -o hello
./hello
```

---

## 4. Using `libstd/` (Standard C, POSIX & SDL3)

Instead of re-declaring libc/POSIX signatures manually, import modules from `libstd/` and pass `-I libstd`:

```krust
import "std.kr";

fn main() -> i32 {
    let name = getenv(c"USER");
    if name != null::<u8>() {
        printf(c"user=%s pid=%d\n", name, getpid());
    }
    printf(c"sqrt(2)=%.6f\n", sqrt(2.0));
    0
}
```

```bash
./build/krustc app.kr -I libstd -O2 -o app
./app
```

Notes:
- `import "std.kr";` pulls in all 17 `libc/` modules and 21 `posix/` modules, automatically linking `-lc`, `-lm`, `-lpthread`, and `-ldl`.
- To keep link dependencies minimal, import specific modules instead (e.g., `import "libc/stdio.kr";` or `import "posix/socket.kr";`).
- `sdl3.kr` is intentionally separate from `std.kr` so non-GUI programs do not link `libSDL3`. Use `import "sdl3.kr";` with `-I libstd`.

See the full module list in [libstd/README.md](file:///var/home/nkhoi/Projects/Krust/libstd/README.md).

---

## 5. Multi-File Projects & Separate Compilation

Split code across multiple `.kr` files with `import`:

```krust
// math_util.kr
#[local]
static g_internal: i32 = 100; // Private to math_util.kr

fn double_it(x: i32) -> i32 {
    x * 2
}
```

```krust
// main.kr
import "math_util.kr";

#[link("c")]
extern "C" {
    fn printf(fmt: const *u8, ...) -> i32;
}

#[local]
static g_internal: i32 = 7; // Does not collide with math_util.kr

fn main() -> i32 {
    printf(c"%d\n", double_it(g_internal));
    0
}
```

Compile directly from the entry file:

```bash
./build/krustc main.kr -O2 -o app
```

When producing a native executable, `krustc` automatically compiles every transitively imported `.kr` file as a separate translation unit (deduplicated by canonical path) and links them together. Items marked `#[local]` stay private to their defining file.

For manual separate compilation (e.g., from a Makefile):

```bash
./build/krustc math_util.kr -c -O2 -o math_util.o
./build/krustc main.kr -c -O2 -o main.o
./build/krustc main.o math_util.o -o app
```

---

## 6. Linking with C Code

Compile your C file to an object file and pass it directly to `krustc`:

```bash
clang -c -O2 -fPIC helper.c -o helper.o
./build/krustc main.kr helper.o -o app
```

You can pass extra linker flags using `-l<lib>`, `-L<dir>`, and `-Wl,<arg>`. For full ABI and callback details, see [C Interoperability & ABI Guide](file:///var/home/nkhoi/Projects/Krust/docs/c_interop_and_abi.md).

---

## 7. Running the Example Programs & SDL3 Games

```bash
# Core systems examples
./build/krustc examples/posix_demo.kr -O2 -o posix_demo && ./posix_demo
./build/krustc examples/bitfield_and_fam.kr -O2 -o bitfield_and_fam && ./bitfield_and_fam
./build/krustc examples/generics_and_match.kr -O2 -o generics_and_match && ./generics_and_match

# SDL3 games (auto-links libSDL3)
./build/krustc examples/snake.kr -O2 -o snake && ./snake
./build/krustc examples/tetris.kr -O2 -o tetris && ./tetris
./build/krustc examples/pong.kr -O2 -o pong && ./pong
./build/krustc examples/breakout.kr -O2 -o breakout && ./breakout
```

### Game Controls

- **Snake (`examples/snake.kr`)**:
  - `Arrow Keys` / `WASD` — Move (prevents instant 180° reversal)
  - `P` — Pause / Resume
  - `R` / `Enter` / `Space` — Restart
  - `Q` / `Esc` — Quit
  - `--frames N` — Run `N` frames and exit (e.g., `SDL_VIDEODRIVER=dummy ./snake --frames 10`)
- **Tetris (`examples/tetris.kr`)**:
  - `Left` / `Right` (`A` / `D`) — Move horizontally
  - `Up` / `W` / `X` — Rotate with wall kicks
  - `Down` / `S` — Soft drop (+1 pt/row)
  - `Space` — Hard drop (+2 pt/row)
  - `C` / `Z` — Hold piece
  - `P` — Pause / Resume
  - `R` / `Enter` — Restart
  - `Q` / `Esc` — Quit
  - `--frames N` — Run `N` frames and exit
- **Pong (`examples/pong.kr`)**:
  - `W` / `S` — Left paddle; `Up` / `Down` — Right paddle
  - `P` — Pause / Resume; `R` / `Enter` / `Space` — Restart on game over; `Q` / `Esc` — Quit
  - `--frames N` — Run `N` frames and exit
- **Breakout (`examples/breakout.kr`)**:
  - `Left` / `Right` or `A` / `D` — Move paddle
  - `P` — Pause / Resume; `R` / `Enter` / `Space` — Restart; `Q` / `Esc` — Quit
  - `--frames N` — Run `N` frames and exit

---

## 8. Inspecting Compiler Output

When debugging codegen or semantic errors, inspect each stage of the pipeline:

```bash
./build/krustc app.kr --emit=tokens          # Token stream with line:col
./build/krustc app.kr --emit=ast             # Parsed AST
./build/krustc app.kr --emit=sema            # Type-checked AST + layouts + monomorphized symbols
./build/krustc app.kr --emit=llvm-ir -O2     # Optimized LLVM IR
./build/krustc app.kr --emit=asm -o app.s    # Target assembly
./build/krustc app.kr -c -o app.o            # Native ELF object file
```
