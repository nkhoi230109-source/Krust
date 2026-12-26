#include "krust/AST/ASTContext.h"
#include "krust/AST/ASTPrinter.h"
#include "krust/AST/RecursiveASTVisitor.h"
#include "krust/Basic/TargetInfo.h"
#include "krust/Lex/Lexer.h"
#include "krust/Parse/Parser.h"
#include "test_harness.h"

#include <sstream>

using namespace krust;

struct ParseResult
{
    SourceManager sm;
    TargetInfo target = TargetInfo::fromTripleString("x86_64-unknown-linux-gnu");
    std::unique_ptr<DiagnosticsEngine> diags;
    StoredDiagnosticConsumer *consumer = nullptr;
    std::unique_ptr<ASTContext> ctx;
    TranslationUnit *tu = nullptr;
};

static std::unique_ptr<ParseResult> parseCode(const std::string &src)
{
    auto r = std::make_unique<ParseResult>();
    auto c = std::make_unique<StoredDiagnosticConsumer>();
    r->consumer = c.get();
    r->diags = std::make_unique<DiagnosticsEngine>(r->sm, std::move(c));
    r->ctx = std::make_unique<ASTContext>(r->target);
    auto fid = r->sm.addMemoryBuffer("test.kr", src);
    Lexer lex(fid, r->sm, *r->diags);
    Parser p(lex.lexAll(), fid, *r->ctx, *r->diags);
    r->tu = p.parseTranslationUnit();
    return r;
}

KTEST(parser_nested_generics_and_const_ptr)
{
    auto r = parseCode(R"(
        struct Box<T> { val: T }
        struct Ring<T, const N: usize> { slots: [T; N] }
        extern "C" {
            extern static environ: const *const *u8;
        }
        fn f(x: Box<Ring<u8, 64>>) -> usize {
            sizeof(Ring<u8, 64>)
        }
    )");
    KASSERT(!r->diags->hasErrors());
    KASSERT_EQ(r->tu->decls.size(), 4ULL);
    auto *ext = r->tu->decls[2]->externBlock;
    KASSERT_EQ(ext->statics.size(), 1ULL);
    auto *ty = ext->statics[0]->type;
    KASSERT(ty->kind == TypeExprKind::ConstPtr);
    KASSERT(ty->pointee->kind == TypeExprKind::ConstPtr);
}

KTEST(parser_rejects_invalid_receivers)
{
    auto r1 = parseCode("struct S { x: i32 } impl S { fn bad(&self) {} }");
    KASSERT(r1->diags->hasErrors());
    KASSERT(r1->consumer->diagnostics()[0].id == DiagID::InvalidReceiver);

    auto r2 = parseCode("struct S { x: i32 } impl S { fn bad(const *self) {} }");
    KASSERT(r2->diags->hasErrors());
    KASSERT(r2->consumer->diagnostics()[0].id == DiagID::InvalidReceiver);
}

KTEST(parser_ast_visitor_and_printer)
{
    auto r = parseCode("fn add(a: i32, b: i32) -> i32 { a + b }");
    KASSERT(!r->diags->hasErrors());

    struct CountingVisitor : RecursiveASTVisitor<CountingVisitor>
    {
        int exprs = 0;
        bool visitExpr(Expr *)
        {
            ++exprs;
            return true;
        }
    };
    CountingVisitor v;
    v.traverseTranslationUnit(r->tu);
    KASSERT(v.exprs >= 4); // block, binary, path a, path b

    std::ostringstream oss;
    ASTPrinter printer(oss);
    printer.print(*r->tu);
    KASSERT(oss.str().find("FnDecl add") != std::string::npos);
}

KTEST(parser_chained_cmp_rejected)
{
    auto r = parseCode("fn f(a: i32, b: i32, c: i32) -> bool { a < b < c }");
    KASSERT(r->diags->hasErrors());
}

void registerParserTests()
{}
