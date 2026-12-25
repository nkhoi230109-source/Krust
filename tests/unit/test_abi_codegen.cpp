#include "test_harness.h"
#include "krust/AST/ASTContext.h"
#include "krust/Basic/TargetInfo.h"
#include "krust/CodeGen/CodeGen.h"
#include "krust/CodeGen/TargetABI.h"
#include "krust/Lex/Lexer.h"
#include "krust/Parse/Parser.h"
#include "krust/Sema/Sema.h"

using namespace krust;

KTEST(abi_sysv_x86_64_classification) {
    SourceManager sm;
    auto target = TargetInfo::fromTripleString("x86_64-unknown-linux-gnu");
    DiagnosticsEngine diags(sm, std::make_unique<StoredDiagnosticConsumer>());
    ASTContext ctx(target);
    auto fid = sm.addMemoryBuffer("abi.kr", R"(
        #[repr(C)] struct Small { a: i32, b: i32 }
        #[repr(C)] struct TwoReg { a: i64, b: f64 }
        #[repr(C)] struct Big { data: [u64; 4] }
    )");
    Lexer lex(fid, sm, diags);
    Parser p(lex.lexAll(), fid, ctx, diags);
    auto *tu = p.parseTranslationUnit();
    Sema sema(ctx, sm, diags);
    KASSERT(sema.analyze(tu));

    llvm::LLVMContext lctx;
    TargetABI abi(target, sema.layout());
    auto *dummyTy = llvm::StructType::get(lctx, {});
    auto cSmall = abi.classifyParam(tu->decls[0]->structDecl->resolvedType, dummyTy, lctx, true);
    auto cTwo = abi.classifyParam(tu->decls[1]->structDecl->resolvedType, dummyTy, lctx, true);
    auto cBig = abi.classifyParam(tu->decls[2]->structDecl->resolvedType, dummyTy, lctx, true);
    auto rBig = abi.classifyReturn(tu->decls[2]->structDecl->resolvedType, dummyTy, lctx, true);

    KASSERT(cSmall.kind == ABIArgInfo::Kind::Coerce && cSmall.coerceType->isIntegerTy(64));
    KASSERT(cTwo.kind == ABIArgInfo::Kind::Coerce && cTwo.coerceType->isStructTy());
    KASSERT(cBig.kind == ABIArgInfo::Kind::IndirectByVal);
    KASSERT(rBig.kind == ABIArgInfo::Kind::IndirectSRet);
}

KTEST(codegen_verifies_ir_and_optimizes) {
    SourceManager sm;
    auto target = TargetInfo::host();
    DiagnosticsEngine diags(sm, std::make_unique<StoredDiagnosticConsumer>());
    ASTContext ctx(target);
    auto fid = sm.addMemoryBuffer("cg.kr", R"(
        fn square<T>(x: T) -> T { x }
        fn main() -> i32 {
            let a = square(42);
            a
        }
    )");
    Lexer lex(fid, sm, diags);
    Parser p(lex.lexAll(), fid, ctx, diags);
    auto *tu = p.parseTranslationUnit();
    Sema sema(ctx, sm, diags);
    KASSERT(sema.analyze(tu));

    CodeGen cg(target, sema.layout(), diags);
    KASSERT(cg.generate(*tu, "cg.kr", OptLevel::O2));
    std::string ir = cg.dumpIR();
    KASSERT(ir.find("@main()") != std::string::npos);
    KASSERT(ir.find("ret i32 42") != std::string::npos); // LLVM O2 folded it!
}

KTEST(abi_sysv_packed_noclass_regstate_and_ext) {
    SourceManager sm;
    auto target = TargetInfo::fromTripleString("x86_64-unknown-linux-gnu");
    DiagnosticsEngine diags(sm, std::make_unique<StoredDiagnosticConsumer>());
    ASTContext ctx(target);
    auto fid = sm.addMemoryBuffer("abi2.kr", R"(
        #[repr(C, packed)] struct Packed9 { a: u8, b: u64 }
        #[repr(C, align(16))] struct Pad16 { a: u64 }
        #[repr(C)] struct Tail16 { a: u64, b: u8 }
        #[link("c")]
        extern "C" {
            fn f_narrow(b: bool, x: i8, y: u8) -> i8;
        }
        fn main() -> i32 {
            let p = Packed9 { a: 1u8, b: 2u64 };
            let _ = p.b;
            f_narrow(true, -1i8, 2u8) as i32
        }
    )");
    Lexer lex(fid, sm, diags);
    Parser p(lex.lexAll(), fid, ctx, diags);
    auto *tu = p.parseTranslationUnit();
    Sema sema(ctx, sm, diags);
    KASSERT(sema.analyze(tu));

    llvm::LLVMContext lctx;
    TargetABI abi(target, sema.layout());
    auto *dummyTy = llvm::StructType::get(lctx, {});
    auto cP9 = abi.classifyParam(tu->decls[0]->structDecl->resolvedType, dummyTy, lctx, true);
    auto rP9 = abi.classifyReturn(tu->decls[0]->structDecl->resolvedType, dummyTy, lctx, true);
    auto cPad16 = abi.classifyParam(tu->decls[1]->structDecl->resolvedType, dummyTy, lctx, true);
    KASSERT(cP9.kind == ABIArgInfo::Kind::IndirectByVal);
    KASSERT(rP9.kind == ABIArgInfo::Kind::IndirectSRet);
    KASSERT(cPad16.kind == ABIArgInfo::Kind::Coerce && cPad16.coerceType->isIntegerTy(64));

    SysVRegState regs;
    regs.freeIntRegs = 1;
    auto cTail = abi.classifyParam(tu->decls[2]->structDecl->resolvedType, dummyTy, lctx, true, &regs);
    KASSERT(cTail.kind == ABIArgInfo::Kind::IndirectByVal);

    CodeGen cg(target, sema.layout(), diags);
    KASSERT(cg.generate(*tu, "abi2.kr", OptLevel::O0));
    std::string ir = cg.dumpIR();
    KASSERT(ir.find("load i64, ptr") != std::string::npos);
    KASSERT(ir.find("align 1") != std::string::npos);
    KASSERT(ir.find("zeroext") != std::string::npos);
    KASSERT(ir.find("signext") != std::string::npos);
}

KTEST(abi_win64_aggregate_classification) {
    SourceManager sm;
    auto target = TargetInfo::fromTripleString("x86_64-pc-windows-msvc");
    DiagnosticsEngine diags(sm, std::make_unique<StoredDiagnosticConsumer>());
    ASTContext ctx(target);
    auto fid = sm.addMemoryBuffer("w64.kr", R"(
        #[repr(C)] struct S3 { a: u8, b: u8, c: u8 }
        #[repr(C)] struct S8 { a: u32, b: u32 }
        #[repr(C)] struct S16 { a: u64, b: u64 }
    )");
    Lexer lex(fid, sm, diags);
    Parser p(lex.lexAll(), fid, ctx, diags);
    auto *tu = p.parseTranslationUnit();
    Sema sema(ctx, sm, diags);
    KASSERT(sema.analyze(tu));

    llvm::LLVMContext lctx;
    TargetABI abi(target, sema.layout());
    auto *dummyTy = llvm::StructType::get(lctx, {});
    auto p3 = abi.classifyParam(tu->decls[0]->structDecl->resolvedType, dummyTy, lctx, true);
    auto r3 = abi.classifyReturn(tu->decls[0]->structDecl->resolvedType, dummyTy, lctx, true);
    auto p8 = abi.classifyParam(tu->decls[1]->structDecl->resolvedType, dummyTy, lctx, true);
    auto r8 = abi.classifyReturn(tu->decls[1]->structDecl->resolvedType, dummyTy, lctx, true);
    auto p16 = abi.classifyParam(tu->decls[2]->structDecl->resolvedType, dummyTy, lctx, true);
    auto r16 = abi.classifyReturn(tu->decls[2]->structDecl->resolvedType, dummyTy, lctx, true);

    KASSERT(p3.kind == ABIArgInfo::Kind::IndirectByVal);
    KASSERT(r3.kind == ABIArgInfo::Kind::IndirectSRet);
    KASSERT(p8.kind == ABIArgInfo::Kind::Coerce && p8.coerceType->isIntegerTy(64));
    KASSERT(r8.kind == ABIArgInfo::Kind::Coerce && r8.coerceType->isIntegerTy(64));
    KASSERT(p16.kind == ABIArgInfo::Kind::IndirectByVal);
    KASSERT(r16.kind == ABIArgInfo::Kind::IndirectSRet);
}

void registerABICodeGenTests() {}
