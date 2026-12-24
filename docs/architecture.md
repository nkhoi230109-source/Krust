# Compiler Architecture (`krustc`)

`krustc` is structured as a strictly layered, **Clang/LLVM-style** compiler. Each layer compiles to an independent static library with a one-way dependency DAG, keeping lexing, parsing, semantic analysis, ABI lowering, and LLVM IR generation cleanly decoupled.

## 1. High-Level Pipeline Diagram

```mermaid
flowchart LR
    Src["Source (.kr)"] --> Basic["Basic\n(SourceManager, Diagnostics,\nTargetInfo, TokenKinds)"]
    Basic --> Lex["Lex\n(Token, Lexer)"]
    Lex --> AST["AST\n(Types, Nodes, ASTContext,\nRecursiveASTVisitor, ASTPrinter)"]
    Lex --> Parse["Parse\n(Recursive Descent + Pratt)"]
    AST --> Parse
    Parse --> Sema["Sema\n(Scope, Layout, ConstEval,\nTypeUnifier, Monomorphizer)"]
    Sema --> CodeGen["CodeGen\n(TargetABI, CGModule,\nLLVM 23 PassBuilder)"]
    CodeGen --> Emit["Output\n(tokens / ast / sema /\nllvm-ir / asm / obj / bin)"]
    Frontend["Frontend\n(CompilerInstance)"] --- Parse
    Frontend --- Sema
    Frontend --- CodeGen
    Driver["Driver\n(Options, Multi-TU,\nLinker Invocation)"] --- Frontend
```

## 2. Layered Libraries

| Library | Clang Equivalent | Responsibilities |
| :--- | :--- | :--- |
| `krustBasic` | `clangBasic` | Source buffer management and line tables (`SourceManager`), source locations/ranges (`SourceLocation`, `SourceRange`), diagnostic engine with ANSI colors, carets, and fix-it hints (`DiagnosticsEngine`, `TextDiagnosticPrinter`), target triple/pointer/ABI queries (`TargetInfo`), and token enum names (`TokenKinds.h`). |
| `krustLex` | `clangLex` | On-demand zero-copy lexer handling multi-base integer literals (`0x`, `0o`, `0b`), numeric suffixes, escape sequences, C strings (`c"..."`), byte literals (`b'...'`), and nested block comments (`/* /* */ */`). |
| `krustAST` | `clangAST` | Interned/immutable type system (`TypeContext`), arena-allocated AST nodes (`ASTContext`), CRTP visitor (`RecursiveASTVisitor<Derived>`) for easy lint/analysis extensions, deep AST cloning for monomorphization, and `ASTPrinter` for `--emit=ast` / `--emit=sema`. |
| `krustParse` | `clangParse` | Recursive-descent parser combined with Pratt precedence climbing for expressions, unambiguous generic/turbofish parsing (`>>` angle-bracket splitting), block-like postfix boundary rules, and synchronization-point error recovery. |
| `krustSema` | `clangSema` | Multi-pass semantic analysis: recursive `import` resolution (with `-I` search paths, cycle checks, and `#[local]` isolation), declaration registration, alias/header resolution, target-aware record layout (`Layout.cpp`), constant evaluation (`ConstEval.cpp`), local union-find type inference (`TypeUnifier.cpp`), and worklist-based monomorphization (`Monomorphizer.cpp`). |
| `krustCodeGen` | `clangCodeGen` | `TargetABI` implements C ABI classification (x86_64 SysV `INTEGER`/`SSE`/`MEMORY`/`byval`/`sret`, exact SysV `va_arg` lowering, plus hooks for AAPCS64/Win64). `CGModule` lowers typed AST + monomorphized instances to LLVM 23 IR (opaque pointers, explicit padding fields for `#[repr(C)]`/`#[packed]`, `verifyModule`, and New Pass Manager `PassBuilder`). |
| `krustFrontend` | `clangFrontend` | `CompilerInstance` owns the full single-translation-unit compilation lifecycle (`SourceManager`, `DiagnosticsEngine`, `ASTContext`, pipeline dispatch), making it straightforward to embed in future tools or an LSP server. |
| `krustDriver` | `clangDriver` | CLI option parsing (`-o`, `-c`, `--emit=...`, `-O0..O3|-Os|-Oz`, `--target=`, `-I`, `-l`, `-L`, `-Wl,`, `-Werror`, `-w`), multi-TU orchestration (automatically compiling transitively imported `.kr` files when linking), deduplicating `#[link("...")]` flags, and invoking the system linker (`clang`/`cc`/`gcc`). |
| `krustc` | `tools/driver` | Thin executable entry point forwarding directly to `krust::Driver::run`. |

## 3. Semantic Analysis (`Sema`) Phases

1. **Import Resolution**: Recursively loads `import "..."` files relative to the importing file (falling back to `-I` search paths). Detects import cycles, skips re-loading already-visited files, excludes `#[local]` items from leaking across files, and records canonical paths in `TranslationUnit::importedFiles` for automatic separate compilation during linking.
2. **Pass 1 — Declaration Registration**: Registers all top-level `struct`, `union`, `enum`, `type`, `const`, `static`, `fn`, and `extern` symbols into separate Type and Value namespaces, allowing forward references anywhere in a translation unit.
3. **Pass 2 — Type Alias, Enum Header & Aggregate/Function Header Resolution**: Resolves `type` aliases (with cycle detection), enum underlying integer types, struct/union field types, static/const types, function signatures, and `impl` headers (enforcing that `impl` only targets structs).
4. **Pass 3 — Layout & Constant Verification**: Detects infinite-size recursive value types, computes byte offsets/sizes/alignments using `TargetInfo` plus `#[align(N)]` and `#[packed]`/`#[packed(N)]`, evaluates `const` declarations, evaluates enum discriminants (allowing enums to reference `const` values), and validates `static` initializers.
5. **Pass 4 — Non-Generic Body Checking & Local Unification**: Type-checks every non-generic function and method body with an isolated `TypeUnifier` (`?Int`, `?Float`, `?Ptr`, `?Any`). Rejects behavioral inference and queues monomorphization requests for instantiated generic calls.
6. **Pass 5 — Monomorphization Worklist**: Clones and type-checks generic functions, structs, unions, and methods for each concrete `(TypeArg / ConstArg)` tuple until the worklist is empty (handling transitive generics and enforcing a recursion depth limit of 64). Assigns deterministic mangled symbols (`_KR_...`).
7. **Pass 6 — Generic Template Sanity Check & `main` Validation**: Checks uninstantiated generic bodies for disallowed operations (e.g., applying `+` or `.field` to an unconstrained `T`) and validates `main`'s return type (`i32` or `()`).

## 4. LLVM 23 Backend Notes

- Uses LLVM **opaque pointers** (`ptr`), `Intrinsic::getOrInsertDeclaration`, and `Module::setTargetTriple(llvm::Triple)`.
- Uses `BasicBlock::hasTerminator()` rather than `getTerminator() != nullptr` (required by LLVM 23 assertions on incomplete blocks).
- Uses LLVM's New Pass Manager (`PassBuilder::buildPerModuleDefaultPipeline`). Because `llvm::OptimizationLevel` in LLVM 23 exposes `O0`–`O3`, `krustc`'s `-Os` and `-Oz` run the `O2` pipeline after attaching `OptimizeForSize` (and `MinSize` for `-Oz`) function attributes.
- Emits `FCmpUNE` for floating-point `!=` so IEEE-754 `NaN != NaN` evaluates to `true`.
- Every generated module passes `llvm::verifyModule` before optimization and code emission.

## 5. How to Extend `krustc`

- **Add a new target ABI**: extend `TargetABI::classifyParam`, `classifyReturn`, and `emitVaArg` in [lib/CodeGen/TargetABI.cpp](file:///var/home/nkhoi/Projects/Krust/lib/CodeGen/TargetABI.cpp).
- **Add a diagnostic**: add an enumerator to `DiagID` in [include/krust/Basic/Diagnostic.h](file:///var/home/nkhoi/Projects/Krust/include/krust/Basic/Diagnostic.h), map its code in [lib/Basic/Diagnostic.cpp](file:///var/home/nkhoi/Projects/Krust/lib/Basic/Diagnostic.cpp), and call `diags_.error(...)` / `warn(...)` with a `SourceRange` and optional `FixItHint`.
- **Add a lint, formatter, or analyzer pass**: subclass `RecursiveASTVisitor<MyPass>` from [include/krust/AST/RecursiveASTVisitor.h](file:///var/home/nkhoi/Projects/Krust/include/krust/AST/RecursiveASTVisitor.h) and attach it inside `CompilerInstance`.
- **Add an optimization pass**: register callbacks on `PassBuilder` in [lib/CodeGen/CodeGen.cpp](file:///var/home/nkhoi/Projects/Krust/lib/CodeGen/CodeGen.cpp).
- **Add DWARF debug info**: build a `CGDebugInfo` companion to `CGModule` using `llvm::DIBuilder`.
