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
- **Opaque handles**: declare forward-declared C structs/unions directly with `struct SSL_CTX;` or `union Foo;` (no dummy `_opaque: u8` field required). `*SSL_CTX` / `const *SSL_CTX` and `*self` methods in `impl SSL_CTX` are permitted; by-value usage is rejected (`E0215`). A forward declaration merges cleanly with a later concrete definition in the same translation unit.
- **Raw identifiers**: use `r#type`, `r#match`, etc. to preserve exact C field and parameter names when they collide with Krust keywords.
- **Anonymous nested records & field attributes**: anonymous `struct { ... }` / `union { ... }` blocks and field-level `#[align(N)]` / `#[packed]` / `#[packed(N)]` match GCC layout and precedence rules.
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

Function pointer types are nullable: untyped `null` initializes, assigns to, and compares for equality (`==` / `!=`) with any function pointer type, including module-scope `static` tables (`static g_cb: QSortCmp = null;`). Function-pointer struct/union fields can also be invoked directly (`vt.op(x)` / `vt->op(x)`).

See [tests/e2e/c_abi_interop.kr](file:///var/home/nkhoi/Projects/Krust/tests/e2e/c_abi_interop.kr), [tests/e2e/p0_ffi_features.kr](file:///var/home/nkhoi/Projects/Krust/tests/e2e/p0_ffi_features.kr), and [tests/e2e/c_helpers/interop_helper.c](file:///var/home/nkhoi/Projects/Krust/tests/e2e/c_helpers/interop_helper.c) for two-way C/Krust interop tests covering callbacks, exported symbols, opaque handles, anonymous records, field alignment overrides, and aggregates.

---

## 4. Aggregate Layout & System V x86_64 ABI

### Layout Computation

`LayoutCalculator` ([lib/Sema/Layout.cpp](file:///var/home/nkhoi/Projects/Krust/lib/Sema/Layout.cpp)) calculates field offsets, padding, alignment, and total size identically to C:

- **`#[repr(C)] struct`**: preserves declaration order, aligns each field to its natural alignment (capped by outer `#[packed]`/`#[packed(N)]` and field `#[packed]`/`#[packed(N)]`, then raised by field `#[align(N)]` matching GCC precedence), and pads total size to the maximum alignment (raised by record `#[align(N)]`).
- **`#[repr(C)] union`**: all fields start at offset `0`; size equals max field size rounded up to max alignment.
- **Anonymous nested `struct` / `union`**: retain their own internal layout unless marked `#[packed]` themselves; outer `#[packed]` caps only their placement alignment (verified against GCC).
- **`CGModule`** emits packed LLVM structs with explicit `[N x i8]` padding fields so LLVM's physical layout matches `LayoutCalculator` byte-for-byte. Field loads and stores propagate exact `resolvedAccessAlign` so unaligned `#[packed]` fields emit `align 1` instead of UB natural alignment.

Both `libstd/` (`48/48` glibc checks) and `sdl3.kr` (`21/21` SDL 3.4.22 checks) are verified against the host headers at runtime in `e2e_tests`.

### x86_64 System V & Win64 Calling Convention (`TargetABI`)

For `extern "C"` functions on x86_64 Linux/BSD, `TargetABI` ([lib/CodeGen/TargetABI.cpp](file:///var/home/nkhoi/Projects/Krust/lib/CodeGen/TargetABI.cpp)) classifies by-value aggregates into eightbytes matching Clang/GCC:

| Aggregate Shape | Parameter Passing | Return Passing |
| :--- | :--- | :--- |
| ≤ 8 bytes, `INTEGER` | Coerced to `i8`/`i16`/`i32`/`i64` | Coerced to `i8`/`i16`/`i32`/`i64` |
| ≤ 8 bytes, `SSE` | Coerced to `float`/`double` | Coerced to `float`/`double` |
| 9–16 bytes, single populated eightbyte (`NoClass` hi) | Coerced to single `loTy` (clamped `memcpy`) | Coerced to single `loTy` (clamped `memcpy`) |
| 9–16 bytes, `INTEGER`/`SSE` pair | Coerced to `{ loTy, hiTy }` | Coerced to `{ loTy, hiTy }` |
| > 16 bytes, unaligned/`#[packed]` field, or `MEMORY` | Hidden pointer with `byval(T)` + `align` | Hidden first pointer with `sret(T)` + `align` |

Additional System V AMD64 rules enforced identically on caller and callee:
- **Byte-range classification**: fields spanning the eightbyte boundary (bytes 7–8) classify into both `lo` and `hi`.
- **Unaligned field detection (`hasUnalignedField`)**: any unaligned field inside a struct, union, or array forces the whole aggregate to `MEMORY` (`byval`/`sret`); a `#[packed]` struct whose fields remain naturally aligned stays in registers.
- **Atomic register allocation (`SysVRegState`)**: tracks `freeIntRegs = 6` and `freeSSERegs = 8` (decrementing `freeIntRegs` for `sret`). If an aggregate does not fit completely in the remaining registers, the entire aggregate passes on the stack (`byval`).
- **Clamped coercion `memcpy`**: odd-sized and padded aggregates copy `min(sizeof(T), storeSize(coerceType))` bytes through a zero-initialized temp slot to prevent stack over-reads/overwrites.
- **Scalar integer extensions**: `bool`/`i8`/`u8`/`i16`/`u16` and narrow-underlying-type enums emit `zeroext` / `signext` attributes on `extern "C"` declarations and calls.
- **Win64 aggregate classification**: aggregates of size `1`/`2`/`4`/`8` bytes coerce to `i8`/`i16`/`i32`/`i64`; all other sizes use `IndirectByVal`/`IndirectSRet` (unit-tested; execution pending Windows CI).

Verified in [test_abi_codegen.cpp](file:///var/home/nkhoi/Projects/Krust/tests/unit/test_abi_codegen.cpp), [c_abi_interop.kr](file:///var/home/nkhoi/Projects/Krust/tests/e2e/c_abi_interop.kr), and [sysv_abi_stress.kr](file:///var/home/nkhoi/Projects/Krust/tests/e2e/sysv_abi_stress.kr):
- `SmallPair { a: i32, b: i32 }` (8 B) → coerced to `i64`.
- `Tiny3 { a: u8, b: u8, c: u8 }` (3 B) → coerced to `i32` with safe 3-byte `memcpy`.
- `Aligned16Pad { a: u64 }` (`#[align(16)]`, 16 B) → coerced to single `i64` (empty `hi` eightbyte dropped).
- `MixedPair { x: i64, y: f64 }` (16 B) → coerced to `{ i64, double }`.
- `Packed9 { a: u8, b: u64 }` (`#[packed]`, 9 B) → `byval` / `sret` (`MEMORY`).
- `BigStruct { v: [i64; 4] }` (32 B) → `byval` parameter / `sret` return.

---

## 5. Variadic Arguments & `va_list` Lowering

| Target | `va_list` Layout | Size / Align | Lowering |
| :--- | :--- | :--- | :--- |
| `x86_64` System V | `{ u32 gp_offset, u32 fp_offset, *void overflow_arg_area, *void reg_save_area }` | 24 B / 8 B | `llvm.va_start`/`va_copy`/`va_end` + exact SysV `va_arg` IR lowering: single GP/SSE (including safe 8-byte copy when `size > 8` due to padding), two-GP (`gp_offset <= 32`, step `16`), two-SSE (`fp_offset <= 144`, step `32`, 16-byte XMM slot stride), mixed GP+SSE 16B pairs, and overflow stack fallback (`overflow_arg_area`) with load align capped at `min(8, max(1, alignOf(T)))`. |
| `aarch64` AAPCS64 | `{ *void __stack, *void __gr_top, *void __vr_top, i32 __gr_offs, i32 __vr_offs }` | 32 B / 8 B | Target layout defined in `TargetInfo`/`TargetABI`; uses LLVM `va_arg` fallback (full register-area lowering not yet implemented). |
| `x86_64` Win64 | `*u8` | 8 B / 8 B | Target layout defined in `TargetInfo`/`TargetABI`; uses LLVM `va_arg` fallback. |

When passing `ap` to C functions such as `vsnprintf(buf, size, fmt, &ap)`, `&ap` lowers to LLVM `ptr` matching C's `va_list[1]` array decay on x86_64 SysV.

Default argument promotions are inserted automatically at variadic call sites:
- `bool`, `i8`, `i16` (and signed narrow-underlying-type enums) → sign/zero-extended to `i32`
- `u8`, `u16` (and unsigned narrow-underlying-type enums) → zero-extended to `i32`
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
- Struct fields named after Krust keywords can now be written using raw identifiers (e.g., `r#type`). Existing `libstd/SDL3/sdl3.kr` retains `_opaque` placeholders and `ev_type` for backward compatibility.
- Full C binding roadmap (static aggregate initializers, `#[cfg]`, modules, `extern "system"`/`"stdcall"`, `volatile`, atomics, bitfields, FAM, `long double`, SIMD, and `libclang`-based `krust-bindgen`) is tracked separately.
