# Krust Language Guide

This guide is the complete manual for **Krust v1.0** — a minimalist Rust × C hybrid designed for direct systems programming and C/POSIX interoperability. For the formal grammar, see [grammar.ebnf](file:///var/home/nkhoi/Projects/Krust/docs/grammar.ebnf).

---

## 1. Design Philosophy

Krust combines Rust's clean syntax, expression-oriented blocks, strong typing, `match`, and monomorphized generics with C's predictable memory model:

- **Mutable by default** — no `mut` keyword.
- **Copy by default** — passing by value copies like C; pass `*T` or `const *T` to avoid copying or to mutate.
- **Explicit pointers, no borrow checker / lifetimes / `unsafe`** — direct `*T` and `const *T` pointers with `&x` and `*p`.
- **Distinct `.` and `->` access** — `.` for values, `->` for pointers (no auto-ref / auto-deref on struct fields or methods).
- **Minimal generics** — `<T, const N: usize>` via monomorphization only. No traits, no `where` clauses, no trait solver, no vtables, and no behavioral type inference.
- **C-compatible visibility** — top-level declarations have external linkage by default (no `pub`); use `#[local]` for file-private linkage.
- **`impl` on `struct` only** — receivers are limited to `self` (by copy) and `*self` (by mutable pointer).

---

## 2. Lexical Rules & Literals

- **Comments**: `// line comment` and `/* block comment /* nested */ */`.
- **Integer literals**:
  - Decimal: `42`, `1_000_000`
  - Hexadecimal: `0xFF`, `0xDEAD_BEEF`
  - Octal: `0o755`
  - Binary: `0b1010_0101`
  - Optional suffixes: `i8`, `i16`, `i32`, `i64`, `i128`, `isize`, `u8`, `u16`, `u32`, `u64`, `u128`, `usize`.
- **Floating-point literals**: `3.14`, `1e10`, `1.5e-3`, `1_000.5`, optional suffixes `f32`, `f64`.
- **Boolean literals**: `true`, `false` (type `bool`).
- **Byte literals**: `b'A'`, `b'\n'`, `b'\0'`, `b'\x41'` (type `u8`).
- **C string literals**: `c"/etc/hosts"` (type `const *u8`, always NUL-terminated, placed in `.rodata`).
- **Escapes**: `\n`, `\r`, `\t`, `\\`, `\"`, `\'`, `\0`, `\xHH`.
- **Raw identifiers**: `r#type`, `r#match`, `r#let`, etc. let you use Krust keywords as ordinary identifiers (crucial for C struct fields and parameters such as `SDL_Event.r#type` or OpenGL's `GLDEBUGPROC` parameter `r#type`). The `r#` prefix is stripped in the AST, diagnostics, and LLVM IR symbol/field names.

Unsuffixed numeric literals create local inference variables (`?Int` / `?Float`). If unconstrained at the end of the function body, `?Int` defaults to `i32` and `?Float` defaults to `f64`. Casting a literal directly (`0x1_0000_0000 as u64`) unifies the literal with the target type first so wide values are never truncated through `i32`.

---

## 3. Variables, Constants, and Globals

### Local Variables (`let`)

```krust
let x = 1;            // Inferred as i32, mutable by default
x = 2;
let x = x + 10;       // Shadowing in the same block is supported (like Rust)

let y: u64 = 10;      // Explicit annotation constrains literal to u64
let uninit: va_list;  // Allowed when an explicit type is provided (uninitialized stack slot)
let _ = some_call();  // Wildcard discards value
```

An uninitialized `let` without a type annotation (`let x;`) is rejected (`E0325`).

### Compile-Time Constants (`const`)

```krust
const PAGE_SIZE: usize = 4096usize;
const DOUBLE_PAGE: usize = PAGE_SIZE * 2usize;
```

`const` declarations are allowed at module scope or inside blocks. Their values must be compile-time constant expressions (literals, arithmetic/bitwise/comparison ops, casts, `sizeof`, `alignof`, `offsetof`, enum variants, other `const`s, and single-expression `{ expr }` blocks for const generics). Top-level `const` and `enum` declarations are evaluated lazily with cycle detection, so forward references between `const` and `enum` work in any declaration order.

### Global Variables (`static`)

```krust
static g_bytes_read: i64 = 0;         // External linkage by default (like C)

#[local]
static g_file_private: i32 = 0;       // Internal linkage (file-scoped)

#[local]
#[thread_local]
static g_last_errno: i32 = 0;         // Thread-local storage (TLS)

#[link("c")]
extern "C" {
    extern static environ: const *const *u8; // External symbol defined in libc
}
```

Module-scope `static` initializers support constant integers, floats (including negative `f32`/`f64`), booleans, C strings, `null` (for both `*T`/`const *T` and function pointers), `const`/`enum` references, binary/unary ops, casts, `sizeof`, `alignof`, and `offsetof`.

---

## 4. Type System

### Primitive Types

| Category | Types |
| :--- | :--- |
| Signed integers | `i8`, `i16`, `i32`, `i64`, `i128`, `isize` |
| Unsigned integers | `u8`, `u16`, `u32`, `u64`, `u128`, `usize` |
| Floating-point | `f32`, `f64` |
| Boolean | `bool` |
| Unit (no value) | `()` (functions without `-> T` return `()`) |
| Variadic list | `va_list` (target ABI-dependent opaque struct/pointer) |
| Opaque pointee | `void` — **only valid behind a pointer** (`*void`, `const *void`) |

`isize` and `usize` match the target's pointer width (64 bits on `x86_64`/`aarch64`, 32 bits on 32-bit targets).

### Pointers & `const` Qualification

```krust
let x = 42;
let p: *i32 = &x;          // Mutable pointer to i32
*p = 99;                   // Valid

let cp: const *i32 = p;    // Implicit widening: *T -> const *T
// *cp = 10;               // Error E0313: cannot assign through const *
let back: *i32 = cp as *i32; // Dropping const requires an explicit `as` cast

let np: *i32 = null::<i32>(); // Explicit typed null pointer
let np2: *i32 = null;         // Untyped `null` allowed when expected type is a pointer
```

Pointer reading order is outside-in: `const *const *u8` is a read-only pointer to a read-only pointer to `u8`.

Built-in pointer method:
- `ptr.offset(count: isize)` advances `ptr` by `count * sizeof(T)` bytes (element-typed GEP). It is disallowed on `*void` and `const *void` (`E0315`).

### Arrays

```krust
let a: [i32; 4] = [1, 2, 3, 4];
let zeros: [u8; 128] = [0u8; 128];
let p: *u8 = &zeros[0];
```

Array lengths must be positive compile-time constant integers (`E0331`).

### Function Pointers

```krust
type KrustCb = fn(i32) -> i32;
type QSortCmp = extern "C" fn(const *void, const *void) -> i32;
type SigHandler = extern "C" fn(i32);

struct Hooks {
    on_tick: fn(i32),
}

fn invoke(h: Hooks, dt: i32) {
    h.on_tick(dt);    // Direct call on a FnPtr field (works with `->`, `const *`, and anonymous fields)
    (h.on_tick)(dt);  // Parenthesized form is also valid
}

static g_cb: extern "C" fn(i32) -> i32 = null; // Nullable function pointers
```

- `fn(...)` (Krust ABI) and `extern "C" fn(...)` (C ABI) are distinct types; use `extern "C" fn` for callbacks passed to C libraries (`qsort`, `pthread_create`, `signal`, etc.).
- Untyped `null` unifies with function pointer types for initialization, assignment, and equality comparison (`cb == null`, `null == cb`, `cb != null`). Ordering operators (`<`, `<=`, `>`, `>=`) are disallowed on function pointers directly.
- Explicit `as` casts are allowed between function pointers, raw pointers (`*void`), and integers (e.g., `0isize as SigHandler` for `SIG_DFL`).
- Closures/lambdas with variable capture are not supported.

### Size & Alignment Operators

Krust uses C-style intrinsics without requiring turbofish syntax:

```krust
let sz: usize = sizeof(Timespec);        // Accepts a type or expression
let sz2: usize = sizeof(storage);
let al: usize = alignof(Timespec);
let off: usize = offsetof(Timespec, tv_nsec);
```

All three return `usize` and evaluate at compile time using the target layout.

---

## 5. `struct`, `union`, `enum`, and `type` Aliases

### `struct`

```krust
#[repr(C)]
#[align(8)]
struct Timespec {
    tv_sec: i64,
    tv_nsec: i64,
}

#[repr(C)]
#[packed]
struct PackedHeader {
    kind: u8,
    len: u32,
}

// Forward-declared opaque structs & unions (C handle pattern)
struct SSL_CTX;
union OpaqueUnion;

// Anonymous nested structs & unions (flattened field access, offsetof, and init)
#[repr(C)]
struct Event {
    r#type: u32,
    union {
        code: i32,
        struct {
            lo: u16,
            hi: u16,
        }
    }
}

// Field-level alignment and packing overrides (matching GCC precedence)
#[repr(C)]
struct AlignedField {
    tag: u8,
    #[align(16)]
    data: u32, // Aligned to 16; struct align becomes 16, size 32
}
```

- Field declaration order is preserved deterministically.
- **Opaque / forward-declared records** (`struct Name;`, `union Name;`) may be used behind pointers (`*Name`, `const *Name`) and with `*self` methods in `impl`. By-value usage, `self`, `sizeof`, `alignof`, `offsetof`, initialization, field access, `*p`, `p[i]`, and `p.offset(n)` are rejected (`E0215` / `E0315` / `E0344`). A forward declaration merges cleanly with a later concrete definition in the same translation unit.
- **Anonymous nested `struct` and `union` blocks** flatten their member names into the enclosing record (duplicate flattened names fail with `E0209`). They work with `offsetof`, generic outer records, and `#[packed]` / `#[align(N)]`. Struct initializers must populate every flattened leaf field (and exactly one active branch of each anonymous `union`, otherwise `E0324`).
- **Field attributes**: `#[packed]` / `#[packed(N)]` caps a field's alignment, while `#[align(N)]` raises it (even overriding an outer `#[packed]`, matching GCC). On an anonymous nested record, those attributes apply to both its internal layout and its placement in the parent record.
- Struct initializers must provide every field (shorthand `{ x }` is allowed when variable `x` matches field `x`).
- Infinite-size recursive value structs (`struct Node { next: Node }`) are rejected (`E0207`); use a pointer (`next: *Node`).

### `union`

```krust
#[repr(C)]
union IpcMsg {
    as_int: i32,
    as_ptr: *void,
}

let msg = IpcMsg { as_ptr: null::<void>() }; // Must specify exactly ONE field (E0324 otherwise)
```

All union fields start at offset `0`; the union size is the maximum field size rounded up to the maximum field alignment.

### `enum` (C++-style)

```krust
#[repr(C)]
enum OpenFlag: i32 {
    RdOnly = 0,
    WrOnly = 1,
    RdWr   = 2,
    Create = 64,
}

enum Color: i32 {
    Red = 1,
    Green,    // Automatically 2
    Blue = 10,
}

let flags = OpenFlag::RdOnly as i32;
```

Enums have no ADT payloads. Discriminants must fit within the declared underlying integer type (`E0330`) and can reference `const` declarations.

### `type` Aliases

```krust
type size_t = usize;
type off_t = i64;
```

Cyclic aliases are rejected (`E0206`).

---

## 6. Attributes

Krust standardizes on `#[...]` attribute syntax:

| Attribute | Valid Targets | Purpose |
| :--- | :--- | :--- |
| `#[repr(C)]` | `struct`, `union`, `enum`, anonymous records | Marks C-compatible layout. |
| `#[align(N)]` | `struct`, `union`, `enum`, fields, anonymous records | Forces minimum alignment `N` (`N` must be a power of 2). |
| `#[packed]` / `#[packed(N)]` | `struct`, `union`, `enum`, fields, anonymous records | Caps field/record alignment to `1` (or `N`, power of 2). |
| `#[local]` | `fn`, `static` | Internal (file-scoped) linkage; hidden from `import`ing files. |
| `#[thread_local]` | `static` | Thread-local storage (TLS). |
| `#[link("lib")]` | `extern "C" { ... }` | Automatically passes `-l<lib>` to the linker. |
| `#[export_name = "sym"]` | `fn`, `method`, `static`, `extern` | Overrides the emitted/linked symbol name (`#[link_name = "sym"]` is an alias). |
| `#[inline]` / `#[no_inline]` | `fn`, `method` | Emits LLVM `alwaysinline` / `noinline` function attribute. |

---

## 7. `impl` Blocks & Member Access

- `impl` is allowed **only on `struct`** (rejected on `union`, `enum`, and primitives with `E0208`).
- Receivers are strictly limited to:
  - None (associated function): `RingBuffer::<u8, 128>::capacity()`
  - `self` (by copy): called with `.` (`storage.snapshot()`)
  - `*self` (mutable pointer): called with `->` (`buf_ptr->reset()`)
- `&self` and `const *self` are intentionally forbidden (`E0108`).
- Calling a `*self` method through a `const *T` is forbidden (`E0313`).
- Using `.` on a pointer or `->` on a value is a compile error with a fix-it hint (`E0310`, `E0311`).

```krust
struct Counter {
    value: i32,
}

impl Counter {
    fn zero() -> Counter { Counter { value: 0 } }
    fn get(self) -> i32 { self.value }
    fn inc(*self) { self->value += 1; }
}
```

---

## 8. Control Flow, `match`, and Operators

### Expressions & Loops

Blocks, `if`/`else`, `loop`, and `match` are expressions:

```krust
let max_val = if a > b { a } else { b };

let i = 0;
while i < 5 {
    i += 1;
}

let answer = loop {
    i += 1;
    if i == 7 { continue; }
    if i == 10 { break 42; }
};
```

### `match`

Supports wildcards (`_`), integers (including negative literals), exclusive/inclusive ranges (`a..b`, `a..=b`), byte literals, booleans, enum variants (`Color::Red`), and or-patterns (`0 | 1 | 2`). There is **no fallthrough**, and exhaustiveness is enforced for `bool`, `enum`, and integer scrutinees (including unsuffixed integer literals, `E0335`). Duplicate enum variant arms fail with `E0336`, and empty ranges or arms after `_` warn with `W0338`. Discrete integer/bool/enum matches lower directly to LLVM `switch` instructions.

```krust
fn classify(x: i32) -> i32 {
    match x {
        -5..=-1 => 1,
        0 | 1 | 2 => 2,
        3..10 => 3,
        10..=20 => 4,
        _ => 99,
    }
}
```

### Operator Precedence (lowest to highest)

1. Assignment (right-to-left): `=`, `+=`, `-=`, `*=`, `/=`, `%=`, `&=`, `|=`, `^=`, `<<=`, `>>=`
2. Logical OR (short-circuit): `||`
3. Logical AND (short-circuit): `&&`
4. Comparisons (no chaining allowed): `==`, `!=`, `<`, `<=`, `>`, `>=`
5. Bitwise OR: `|`
6. Bitwise XOR: `^`
7. Bitwise AND: `&`
8. Shifts: `<<`, `>>`
9. Additive: `+`, `-`
10. Multiplicative: `*`, `/`, `%`
11. Cast: `as`
12. Unary prefix: `-`, `!` (logical NOT for `bool`, bitwise NOT for integers), `*`, `&`
13. Postfix: `.`, `->`, `[...]`, `(...)`, `::<...>`

Floating-point `!=` uses IEEE-754 unordered inequality (`FCmpUNE`), so `NaN != NaN` evaluates to `true`. Pointer equality and relational comparisons (`==`, `!=`, `<`, `<=`, `>`, `>=`) allow comparing `*T` against `const *T`. Compound assignment operators validate operand legality (rejecting e.g. `bool += bool` or `f64 &= f64` with `E0319`), and `<<` / `>>` / `<<=` / `>>=` allow differing integer widths. Diverging branches (`return`/`break`/`continue`) are supported in `if`, `match`, and the right-hand side of short-circuit `&&`/`||`.

### Explicit Casts (`as`)

Allowed conversions:
- Integer ↔ integer (sign-extend if source is signed, zero-extend if unsigned, truncate if narrowing)
- Float ↔ float (`fpext` / `fptrunc`)
- Integer ↔ float (`sitofp` / `uitofp` / `fptosi` / `fptoui`)
- `bool` → integer (`0` / `1`)
- `enum` ↔ integer
- Pointer ↔ pointer (including dropping `const`)
- Pointer ↔ integer (`ptrtoint` / `inttoptr`)
- Function pointer ↔ pointer / integer

---

## 9. Generics, Turbofish, and Type Inference

```krust
struct RingBuffer<T, const N: usize> {
    slots: [T; N],
    head: usize,
    tail: usize,
}

impl<T, const N: usize> RingBuffer<T, N> {
    fn capacity() -> usize { N }
    fn snapshot(self) -> usize { self.head }
    fn reset(*self) { self->head = 0; self->tail = 0; }
}

fn identity<T>(x: T) -> T { x }

fn ptr_add<T>(base: *T, count: isize) -> *T {
    let bytes = base as *u8;
    let stride = sizeof(T) as isize;
    bytes.offset(count * stride) as *T
}
```

### What Is Inferred

- Local variable types from their initializer expression.
- Generic type parameters of a function when constrained by value arguments (including nested inside `Struct<T>`, `Union<T>`, arrays, pointers, and function pointers) or a return-type anchor (e.g., `identity(42)` infers `T = i32`, `unbox(Box::<i64> { value: 42i64 })` infers `T = i64`).
- Unsuffixed `?Int` / `?Float` literals unified against parameters, fields, casts, or return types.
- Const generic expressions accept single-expression blocks such as `RingBuffer<u8, { 4 + 4 }>`.

### What Is Intentionally Disallowed

- **No behavioral inference**: the compiler will never guess a type from operators (`a + b`, `a == b`) or method/field accesses when no type anchor exists.
- **No operations on unconstrained `T`**: inside a generic body, `a + b` or `x.field` on an unconstrained type parameter `T` fails with `E0306`. Only copying, taking addresses, passing/returning, pointer casts, `sizeof(T)`, and `alignof(T)` are permitted.
- **Const generics cannot be inferred**: specify them explicitly via turbofish (e.g., `RingBuffer::<u8, 128>`).

Monomorphization produces deterministic mangled symbols (e.g., `_KR_2id_G_i32`) with `linkonce_odr` linkage.

---

## 10. Variadic Functions & `va_list`

Krust provides native `va_list`, `va_start`, `va_arg`, `va_copy`, and `va_end`:

```krust
extern "C" fn sum_ints(count: i32, ...) -> i32 {
    let ap: va_list;
    let cp: va_list;
    va_start(&ap, count);
    va_copy(&cp, &ap);
    let total = 0;
    let i = 0;
    while i < count {
        total += va_arg::<i32>(&cp);
        i += 1;
    }
    va_end(&cp);
    va_end(&ap);
    total
}
```

When calling a variadic function, Krust applies C default argument promotions automatically (`bool`/`i8`/`u8`/`i16`/`u16` and narrow-underlying-type enums → `i32`, `f32` → `f64`). Requesting an unpromoted narrow type or narrow enum in `va_arg::<T>` emits warning `W0333`.

---

## 11. Systems Idioms

### Bitfields

Use an integer backing field with helper methods in `impl`:

```krust
#[repr(C)]
struct TcpFlags {
    bits: u16,
}

impl TcpFlags {
    fn syn(self) -> bool { (self.bits & 0x0002u16) != 0u16 }
    fn set_syn(*self, on: bool) {
        if on { self->bits |= 0x0002u16; } else { self->bits &= !0x0002u16; }
    }
    fn data_offset(self) -> u8 {
        ((self.bits >> 12) & 0x000Fu16) as u8
    }
}
```

### Flexible Array Members (FAM)

Model the fixed header struct and expose a trailing-pointer accessor:

```krust
#[repr(C)]
struct Packet {
    len: u32,
    tag: u32,
}

impl Packet {
    fn payload(*self) -> *u8 {
        (self as *u8).offset(sizeof(Packet) as isize)
    }
}
```

For element types with alignment greater than `1`, round the header offset up: `(sizeof(Header) + alignof(Elem) - 1) & !(alignof(Elem) - 1)`.

See [examples/bitfield_and_fam.kr](file:///var/home/nkhoi/Projects/Krust/examples/bitfield_and_fam.kr) for a full runnable example.
