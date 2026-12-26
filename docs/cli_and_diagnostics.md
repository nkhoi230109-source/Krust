# CLI & Diagnostics Reference

Complete reference for `krustc` command-line options and compiler diagnostic codes.

---

## 1. Command-Line Options

Syntax:

```text
krustc [options] <input files...>
```

| Flag | Description |
| :--- | :--- |
| `-o <file>` / `-o<file>` | Write output to `<file>` (defaults to `a.out` for executables, `<stem>.o` for `-c`, `<stem>.s` for `--emit=asm`, or stdout for `--emit=tokens`/`ast`/`sema`/`llvm-ir`). |
| `-c` | Compile only; emit a native object file (shorthand for `--emit=obj`). |
| `--emit=<kind>` | Select pipeline output: `tokens`, `ast`, `sema`, `llvm-ir` (or `ir`), `asm` (or `s`), `obj` (or `o`), `bin` (or `exe`, default). |
| `-O0` | Disable optimizations (default). |
| `-O1`, `-O2`, `-O3` | LLVM New Pass Manager default optimization pipelines. |
| `-Os` | Optimize for size (runs LLVM `O2` pipeline with `OptimizeForSize` attribute). |
| `-Oz` | Aggressively optimize for size (runs LLVM `O2` pipeline with `OptimizeForSize` + `MinSize` attributes). |
| `--target=<triple>` / `-target <triple>` | Target triple (default: host triple). |
| `-I<dir>` / `-I <dir>` | Add a directory to the `import "..."` search path (e.g., `-I libstd`). |
| `-l<lib>` / `-l <lib>` | Pass `-l<lib>` to the system linker. |
| `-L<dir>` | Pass `-L<dir>` library search path to the system linker. |
| `-Wl,<arg>` | Forward `<arg>` directly to the linker. |
| `-Werror` | Treat all warnings as errors. |
| `-w` | Suppress all warnings. |
| `-fcolor-diagnostics` | Force ANSI color codes in diagnostics. |
| `-fno-color-diagnostics` | Disable ANSI color codes in diagnostics (default when stderr is not a TTY). |
| `-v`, `--version` | Print compiler version and exit. |
| `-h`, `--help` | Print usage summary and exit. |

Non-Krust inputs (such as `.o`, `.a`, `.so`) are accepted when linking (`--emit=bin`) and forwarded directly to the linker.

---

## 2. Common CLI Recipes

```bash
# Build with standard library and O2 optimization
./build/krustc app.kr -I libstd -O2 -o app

# Emit optimized LLVM IR to stdout
./build/krustc app.kr -I libstd --emit=llvm-ir -O2

# Cross-emit assembly for inspection
./build/krustc app.kr --target=x86_64-unknown-linux-gnu --emit=asm -O2 -o app.s

# Produce an object file for linking from C/Make
./build/krustc mylib.kr -c -O2 -o mylib.o

# Link with a custom library path and extra linker flags
./build/krustc app.kr -L./native -lfoo -Wl,-rpath,'$ORIGIN' -o app

# Fail CI on any warning
./build/krustc app.kr -I libstd -Werror -o app
```

---

## 3. Diagnostic Codes

`krustc` formats diagnostics with source file, `line:col`, code, message, caret range, and optional fix-it hints.

### Lexer Errors (`E00xx`)

| Code | Name | Cause |
| :--- | :--- | :--- |
| `E0001` | `InvalidChar` | Unexpected character (e.g., lone `#` outside `#[...]`, or `r#` not followed by an identifier start). |
| `E0002` | `UnterminatedComment` | Block comment `/* ...` not closed before EOF (supports nesting). |
| `E0003` | `UnterminatedString` | String or C-string literal missing closing `"`. |
| `E0004` | `UnterminatedByteLit` | Byte literal missing closing `'`. |
| `E0005` | `InvalidEscape` | Unknown escape sequence or malformed `\xHH`. |
| `E0006` | `InvalidNumberLiteral` | Missing digits, invalid suffix, or 128-bit overflow. |
| `E0007` | `EmptyByteLiteral` | Empty `b''`. |
| `E0008` | `MultiByteLiteral` | Byte literal contains more than one byte. |

### Parser Errors (`E01xx`)

| Code | Name | Cause |
| :--- | :--- | :--- |
| `E0101` | `ExpectedToken` | Missing expected delimiter or keyword. |
| `E0102` | `ExpectedExpr` | Expression expected. |
| `E0103` | `ExpectedType` | Type syntax expected. |
| `E0104` | `ExpectedItem` | Invalid top-level declaration or extern block item. |
| `E0105` | `ExpectedIdent` | Identifier expected. |
| `E0106` | `InvalidAttribute` | Unknown or malformed `#[...]` attribute. |
| `E0107` | `UnexpectedToken` | Disallowed token (e.g., initializer on `extern static`, chained comparisons `a < b < c`). |
| `E0108` | `InvalidReceiver` | Forbidden `impl` receiver (`&self` or `const *self`). Use `self` or `*self`. |
| `E0109` | `InvalidAbi` | Missing ABI string literal after `extern`. |
| `E0110` | `InvalidPattern` | Malformed `match` pattern. |
| `E0111` | `ExpectedFieldInit` | Invalid field entry in struct/union initializer. |

### Declarations, Imports & Layout (`E02xx`)

| Code | Name | Cause |
| :--- | :--- | :--- |
| `E0201` | `FileNotFound` | Input or `import` file could not be opened. |
| `E0202` | `ImportCycle` | Circular `import` dependency detected. |
| `E0203` | `DuplicateDeclaration` | Redefined top-level type, function, static, or const (opaque forward declarations may repeat and merge with one concrete definition of the same kind). |
| `E0204` | `UndefinedSymbol` | Reference to undeclared identifier or path. |
| `E0205` | `UndefinedType` | Reference to unknown type. |
| `E0206` | `TypeAliasCycle` | Cyclic `type` alias chain. |
| `E0207` | `RecursiveType` | Value-recursive struct/union with infinite size. Use a pointer. |
| `E0208` | `ImplOnNonStruct` | `impl` block applied to a `union`, `enum`, or primitive (structs only). |
| `E0209` | `DuplicateField` | Duplicate field in declaration (including flattened anonymous nested records) or initializer. |
| `E0210` | `DuplicateVariant` | Duplicate variant name in `enum`. |
| `E0211` | `DuplicateMethod` | Duplicate method name on a `struct`. |
| `E0212` | `InvalidAttrTarget` | Attribute placed on an unsupported declaration kind. |
| `E0213` | `InvalidAlignValue` | `#[align(N)]` argument missing or not a power of 2. |
| `E0214` | `InvalidPackedValue` | `#[packed(N)]` argument not a power of 2. |
| `E0215` | `VoidValueDisallowed` | `void` or opaque `struct`/`union` used by value, dereferenced, indexed, initialized, field-accessed, or queried via `sizeof`/`alignof`. Use `*T` or `()`. |
| `E0216` | `EmptyUnion` | `union` declared with zero fields. |
| `E0217` | `InvalidExportName` | `#[export_name = "..."]` missing a non-empty string. |
| `E0218` | `MissingMainOrEntry` | Reserved for missing entry-point diagnostics. |

### Type Checking, Inference & Control Flow (`E03xx` / `W03xx`)

| Code | Name | Cause |
| :--- | :--- | :--- |
| `E0301` | `TypeMismatch` | Incompatible types in binding, return, call, operator, or branch. |
| `E0302` | `CannotInferType` | Insufficient type context (e.g., `let p = null;` or unanchored generic arg). |
| `E0303` | `BehavioralInferenceDisallowed` | Generic type parameter cannot be inferred from arguments/return anchor alone. Use turbofish `::<...>`. |
| `E0304` | `InvalidGenericArity` | Wrong number of generic arguments. |
| `E0305` | `InvalidGenericArg` | Invalid type/const generic argument (or uninferred const generic). |
| `E0306` | `GenericOpUnsupported` | Operator, field access, or method call on unconstrained generic `T`. |
| `E0307` | `WrongCallArity` | Wrong number of arguments passed to function or method. |
| `E0308` | `NotCallable` | Calling a non-function-pointer value. |
| `E0309` | `MemberNotFound` | Field, method, associated function, or enum variant not found. |
| `E0310` | `UseArrowForPointer` | Used `.` on a pointer type; switch to `->` (fix-it emitted). |
| `E0311` | `UseDotForValue` | Used `->` on a non-pointer value; switch to `.` (fix-it emitted). |
| `E0312` | `MethodReceiverMismatch` | Receiver mismatch (e.g., calling `self` method via `->` or `*self` method via `.`). |
| `E0313` | `CannotModifyConstPtr` | Attempted write or `*self` call through a `const *T` pointer. |
| `E0314` | `CannotDerefNonPtr` | Unary `*` applied to non-pointer. |
| `E0315` | `CannotOffsetVoidPtr` | `.offset(...)` called on `*void`, `const *void`, or a pointer to an opaque struct/union. Cast to `*u8` or a sized typed pointer first. |
| `E0316` | `InvalidAddressOf` | `&` applied to a non-lvalue temporary. |
| `E0317` | `NotAssignable` | Assignment target is not an lvalue. |
| `E0318` | `InvalidCast` | Unsupported `as` cast. |
| `E0319` | `InvalidBinaryOp` | Binary or compound-assignment operator invalid for operand types (e.g., `bool += bool`, `f64 &= f64`). |
| `E0320` | `InvalidUnaryOp` | Unary operator invalid for operand type. |
| `E0321` | `InvalidIndexTarget` | Indexing applied to non-array/non-pointer. |
| `E0322` | `MissingStructField` | Struct initializer omitted a required field. |
| `E0323` | `UnknownStructField` | Unknown field in struct/union initializer. |
| `E0324` | `UnionInitRequiresOneField` | Union or anonymous nested union initializer must specify exactly one active variant. |
| `E0325` | `UninitializedLetWithoutType` | `let x;` has neither a type annotation nor an initializer. |
| `E0326` | `BreakOutsideLoop` | `break` used outside `while`/`loop`. |
| `E0327` | `ContinueOutsideLoop` | `continue` used outside `while`/`loop`. |
| `E0328` | `InvalidConstExpr` | Non-constant expression in `const`, `static`, array length, or enum discriminant. |
| `E0329` | `ConstDivisionByZero` | Division or modulo by zero during constant evaluation. |
| `E0330` | `EnumValueOverflow` | Enum discriminant overflows its underlying integer type. |
| `E0331` | `ArrayLengthNegativeOrZero` | Array length or repeat count ≤ 0, or empty array literal. |
| `E0332` | `InvalidVaIntrinsic` | Misused `va_start`/`va_arg`/`va_copy`/`va_end`. |
| `W0333` | `VaArgTypePromotedWarning` | `va_arg::<T>` requested a narrow type (`bool`/`i8`/`u8`/`i16`/`u16`/`f32`) or narrow-underlying-type enum subject to C default promotion. |
| `E0334` | `MissingReturnValue` | Bare `return;` in a non-unit function. |
| `E0335` | `NonExhaustiveMatch` | `match` does not cover all enum/bool/integer cases (including unsuffixed integer literals; add missing arms or `_`). |
| `E0336` | `DuplicateMatchArm` | Duplicate match arm for the same enum variant. |
| `E0337` | `InvalidMatchPattern` | Pattern type does not match scrutinee type. |
| `W0338` | `UnreachablePatternWarning` | Match arm appears after a wildcard `_` arm, or range pattern is empty (e.g., `10..5`). |
| `E0339` | `NotAStructOrUnion` | Field access on a non-aggregate type. |
| `W0340` | `UnknownAbiWarning` | Unsupported ABI string; treated as `"C"`. |
| `W0341` | `UnusedLocalWarning` | Reserved for unused local variable warnings. |
| `E0342` | `InvalidMainSignature` | `main` is generic or returns a type other than `i32` or `()`. |
| `E0343` | `GenericDepthExceeded` | Monomorphization recursion depth exceeded limit (64). |
| `E0344` | `InvalidOffsetOf` | `offsetof` applied to a non-struct/non-union type. |
| `E0345` | `ExpectedMutablePtr` | Variadic intrinsic expected mutable `*va_list`. |
| `E0346` | `LiteralOutOfRange` | Integer literal does not fit its type. |
| `E0347` | `ArrayByValueInCAbi` | Array passed or returned by value in an `extern "C"` signature. |
| `E0348` | `MisalignedFieldRef` | `&` applied to an under-aligned field of a packed record. |
| `E0349` | `ConstIndexOutOfBounds` | Constant index outside a named array. |
| `E0219` | `DuplicateParameter` | Two parameters share a name. |
| `E0220` | `ConflictingDeclaration` | Extern declarations of one name disagree. |
| `E0120` | `NestingTooDeep` | Expression or type nested beyond the compiler's limit. |

### CodeGen & Driver Errors (`E05xx`)

| Code | Name | Cause |
| :--- | :--- | :--- |
| `E0501` | `LLVMVerifyFailed` | Internal error: generated LLVM IR failed `llvm::verifyModule`. |
| `E0502` | `TargetInitFailed` | Requested `--target` triple not supported or `TargetMachine` failed. |
| `E0503` | `EmitFailed` | Could not write output IR, assembly, or object file. |
| `E0504` | `LinkFailed` | System linker (`clang`/`cc`/`gcc`) not found or exited non-zero. |
| `E0505` | `DriverInvalidArg` | Unknown CLI flag or missing argument value. |
| `E0506` | `DriverNoInput` | No input files provided. |
| `E0507` | `UnsupportedTargetAbi` | By-value aggregate in the C ABI on a non-x86_64 target. |
