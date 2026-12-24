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

void registerABICodeGenTests() {}
