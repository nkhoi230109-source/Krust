# C Interoperability & ABI Guide

Krust is built to bind C and POSIX APIs directly with zero glue code. This document explains how symbols, memory layouts, calling conventions, callbacks, and variadic arguments interact with C toolchains.

---

## 1. Calling C from Krust

Declare external functions and globals inside an `extern "C"` block with `#[link("...")]`:

```krust
#[link("c")]
extern "C" {
    extern static environ: const *const *u8;

    fn open(pathname: const *u8, flags: i32, ...) -> i32;
    fn read(fd: i32, buf: *void, count: usize) -> isize;
    fn write(fd: i32, buf: const *void, count: usize) -> isize;
    fn close(fd: i32) -> i32;
    fn vsnprintf(str: *u8, size: usize, format: const *u8, ap: *va_list) -> i32;
}
```

- `#[link("m")]`, `#[link("pthread")]`, `#[link("dl")]`, and `#[link("SDL3")]` automatically append `-lm`, `-lpthread`, `-ldl`, and `-lSDL3` when `krustc` invokes the linker (deduplicated automatically).
- `extern static` declares a reference to an external variable without emitting storage.
- For pre-built C and POSIX bindings, see [libstd/README.md](file:///var/home/nkhoi/Projects/Krust/libstd/README.md).

---

## 2. Exporting Krust Functions & Globals to C

Top-level functions and `static` variables have **external linkage by default**:

```krust
static g_counter: i64 = 0;

#[export_name = "krust_exported_add"]
extern "C" fn my_internal_add(a: i32, b: i32) -> i32 {
    a + b
}

#[local]
fn file_private_helper(x: i32) -> i32 {
    x * 2
}
```

Corresponding C declaration:

```c
extern int64_t g_counter;
extern int32_t krust_exported_add(int32_t a, int32_t b);
```

Mark any Krust function called from C with `extern "C"` so `TargetABI` applies the C calling convention and struct/union classification rules.

---

## 3. Passing Function Pointer Callbacks

Always declare C callback parameters and callback implementations as `extern "C" fn(...)`:

```krust
type QSortCmp = extern "C" fn(const *void, const *void) -> i32;

extern "C" fn cmp_i32(a: const *void, b: const *void) -> i32 {
    let x = *(a as const *i32);
    let y = *(b as const *i32);
    if x < y { return -1; }
    if x > y { return 1; }
    0
}
```

For sentinel function pointers such as `SIG_DFL` / `SIG_IGN` / `SIG_ERR`, cast integers explicitly: `0isize as SigHandler`.

See [tests/e2e/c_abi_interop.kr](file:///var/home/nkhoi/Projects/Krust/tests/e2e/c_abi_interop.kr) and [tests/e2e/c_helpers/interop_helper.c](file:///var/home/nkhoi/Projects/Krust/tests/e2e/c_helpers/interop_helper.c) for two-way C/Krust interop tests covering callbacks, exported symbols, and aggregates.

---

## 4. Aggregate Layout & System V x86_64 ABI

### Layout Computation

`LayoutCalculator` ([lib/Sema/Layout.cpp](file:///var/home/nkhoi/Projects/Krust/lib/Sema/Layout.cpp)) calculates field offsets, padding, alignment, and total size identically to C:

- **`#[repr(C)] struct`**: preserves declaration order, aligns each field to its natural alignment (capped by `#[packed]` / `#[packed(N)]`), and pads total size to the maximum alignment (raised by `#[align(N)]`).
- **`#[repr(C)] union`**: all fields start at offset `0`; size equals max field size rounded up to max alignment.
- **`CGModule`** emits packed LLVM structs with explicit `[N x i8]` padding fields so LLVM's physical layout matches `LayoutCalculator` byte-for-byte.

Both `libstd/` (`48/48` glibc checks) and `sdl3.kr` (`21/21` SDL 3.4.22 checks) are verified against the host headers at runtime in `e2e_tests`.

### x86_64 System V Calling Convention (`TargetABI`)

For `extern "C"` functions on x86_64 Linux/BSD, `TargetABI` ([lib/CodeGen/TargetABI.cpp](file:///var/home/nkhoi/Projects/Krust/lib/CodeGen/TargetABI.cpp)) classifies by-value aggregates into eightbytes matching Clang:

| Aggregate Shape | Parameter Passing | Return Passing |
| :--- | :--- | :--- |
| ≤ 8 bytes, `INTEGER` | Coerced to `i8`/`i16`/`i32`/`i64` | Coerced to `i8`/`i16`/`i32`/`i64` |
| ≤ 8 bytes, `SSE` | Coerced to `float`/`double` | Coerced to `float`/`double` |
| 9–16 bytes, `INTEGER`/`SSE` pair | Coerced to `{ loTy, hiTy }` | Coerced to `{ loTy, hiTy }` |
| > 16 bytes or `MEMORY` | Hidden pointer with `byval(T)` + `align` | Hidden first pointer with `sret(T)` + `align` |

Example verified in `tests/unit/test_abi_codegen.cpp` and `tests/e2e/c_abi_interop.kr`:
- `SmallPair { a: i32, b: i32 }` (8 B) → coerced to `i64`.
- `MixedPair { x: i64, y: f64 }` (16 B) → coerced to `{ i64, double }`.
- `BigStruct { v: [i64; 4] }` (32 B) → `byval` parameter / `sret` return.

---

## 5. Variadic Arguments & `va_list` Lowering

| Target | `va_list` Layout | Size / Align | Lowering |
| :--- | :--- | :--- | :--- |
| `x86_64` System V | `{ u32 gp_offset, u32 fp_offset, *void overflow_arg_area, *void reg_save_area }` | 24 B / 8 B | `llvm.va_start`/`va_copy`/`va_end` + full SysV `va_arg` IR branching (`gp_offset <= 40`, `fp_offset <= 160`, fallback to `overflow_arg_area`). |
| `aarch64` AAPCS64 | `{ *void __stack, *void __gr_top, *void __vr_top, i32 __gr_offs, i32 __vr_offs }` | 32 B / 8 B | Target layout defined in `TargetInfo`/`TargetABI`; uses LLVM `va_arg` fallback (full register-area lowering not yet implemented). |
| `x86_64` Win64 | `*u8` | 8 B / 8 B | Target layout defined in `TargetInfo`/`TargetABI`; uses LLVM `va_arg` fallback. |

When passing `ap` to C functions such as `vsnprintf(buf, size, fmt, &ap)`, `&ap` lowers to LLVM `ptr` matching C's `va_list[1]` array decay on x86_64 SysV.

Default argument promotions are inserted automatically at variadic call sites:
- `bool`, `i8`, `i16` → sign/zero-extended to `i32`
- `u8`, `u16` → zero-extended to `i32`
- `f32` → extended to `f64`

---

## 6. Linking C and Krust Together

```bash
# Option 1: Compile C to .o and let krustc link
clang -c -O2 -fPIC helper.c -o helper.o
./build/krustc app.kr helper.o -I libstd -O2 -o app

# Option 2: Compile Krust to .o and link with clang (or CMake)
./build/krustc libkrust.kr -c -O2 -o libkrust.o
clang -O2 main.c libkrust.o -o app
```

---

## 7. Porting Notes & Current Limitations

- `libstd/` layouts and constants currently target **Linux x86_64 glibc (LP64)**. Porting to musl, macOS, or AArch64 requires target-specific struct definitions.
- Only `x86_64` Linux has been executed end-to-end; `aarch64` AAPCS64 and Win64 have `TargetInfo` layout tests only.
- In Krust's flat C-style namespace, structs whose names collide with POSIX functions are suffixed with `_t` (`stat_t`, `statvfs_t`, `sigaction_t`).
- Struct fields named after Krust keywords are renamed (e.g., `SDL_Event.ev_type` instead of `type`).
