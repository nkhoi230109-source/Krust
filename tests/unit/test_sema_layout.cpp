#include "krust/AST/ASTContext.h"
#include "krust/Basic/TargetInfo.h"
#include "krust/Lex/Lexer.h"
#include "krust/Parse/Parser.h"
#include "krust/Sema/Sema.h"
#include "test_harness.h"

using namespace krust;

struct SemaResult
{
    SourceManager sm;
    TargetInfo target = TargetInfo::fromTripleString("x86_64-unknown-linux-gnu");
    std::unique_ptr<DiagnosticsEngine> diags;
    StoredDiagnosticConsumer *consumer = nullptr;
    std::unique_ptr<ASTContext> ctx;
    std::unique_ptr<Sema> sema;
    TranslationUnit *tu = nullptr;
    bool ok = false;
};

static std::unique_ptr<SemaResult> analyzeCode(const std::string &src,
                                               const std::string &triple = "x86_64-unknown-linux-gnu")
{
    auto r = std::make_unique<SemaResult>();
    r->target = TargetInfo::fromTripleString(triple);
    auto c = std::make_unique<StoredDiagnosticConsumer>();
    r->consumer = c.get();
    r->diags = std::make_unique<DiagnosticsEngine>(r->sm, std::move(c));
    r->ctx = std::make_unique<ASTContext>(r->target);
    r->sema = std::make_unique<Sema>(*r->ctx, r->sm, *r->diags);
    auto fid = r->sm.addMemoryBuffer("test.kr", src);
    Lexer lex(fid, r->sm, *r->diags);
    Parser p(lex.lexAll(), fid, *r->ctx, *r->diags);
    r->tu = p.parseTranslationUnit();
    r->ok = r->sema->analyze(r->tu);
    return r;
}

KTEST(layout_repr_c_padding_and_align)
{
    auto r = analyzeCode(R"(
        #[repr(C)]
        struct Padded { a: u8, b: u32, c: u8 }
        #[repr(C)]
        #[packed]
        struct Packed { a: u8, b: u32, c: u8 }
        #[repr(C)]
        #[align(16)]
        struct Aligned { x: i32 }
        #[repr(C)]
        union U { raw: [u8; 10], word: u32 }
    )");
    KASSERT(r->ok);
    auto *padded = r->tu->decls[0]->structDecl;
    KASSERT_EQ(padded->layout.size, 12ULL);
    KASSERT_EQ(padded->layout.align, 4ULL);
    KASSERT_EQ(padded->layout.fieldOffsets[0], 0ULL);
    KASSERT_EQ(padded->layout.fieldOffsets[1], 4ULL);
    KASSERT_EQ(padded->layout.fieldOffsets[2], 8ULL);

    auto *packed = r->tu->decls[1]->structDecl;
    KASSERT_EQ(packed->layout.size, 6ULL);
    KASSERT_EQ(packed->layout.align, 1ULL);

    auto *aligned = r->tu->decls[2]->structDecl;
    KASSERT_EQ(aligned->layout.size, 16ULL);
    KASSERT_EQ(aligned->layout.align, 16ULL);

    auto *u = r->tu->decls[3]->unionDecl;
    KASSERT_EQ(u->layout.size, 12ULL);
    KASSERT_EQ(u->layout.align, 4ULL);
    KASSERT_EQ(u->layout.fieldOffsets[0], 0ULL);
    KASSERT_EQ(u->layout.fieldOffsets[1], 0ULL);
}

KTEST(layout_va_list_targets)
{
    auto x64 = TargetInfo::fromTripleString("x86_64-unknown-linux-gnu");
    auto arm64 = TargetInfo::fromTripleString("aarch64-unknown-linux-gnu");
    auto win64 = TargetInfo::fromTripleString("x86_64-pc-windows-msvc");
    KASSERT_EQ(x64.vaListSize(), 24ULL);
    KASSERT_EQ(x64.vaListAlign(), 8ULL);
    KASSERT_EQ(arm64.vaListSize(), 32ULL);
    KASSERT_EQ(arm64.vaListAlign(), 8ULL);
    KASSERT_EQ(win64.vaListSize(), 8ULL);
}

KTEST(sema_rejects_recursive_struct)
{
    auto r = analyzeCode("struct Node { next: Node }");
    KASSERT(!r->ok);
    bool found = false;
    for (const auto &d : r->consumer->diagnostics())
    {
        if (d.id == DiagID::RecursiveType)
            found = true;
    }
    KASSERT(found);
}

KTEST(sema_allows_self_referential_ptr_struct)
{
    auto r = analyzeCode("struct Node { val: i32, next: *Node }");
    KASSERT(r->ok);
    auto *sd = r->tu->decls[0]->structDecl;
    KASSERT_EQ(sd->layout.size, 16ULL);
    KASSERT_EQ(sd->layout.align, 8ULL);
}

KTEST(sema_rejects_impl_on_union_and_enum)
{
    auto r = analyzeCode(R"(
        union U { a: i32 }
        impl U { fn f(self) {} }
        enum E: i32 { A = 0 }
        impl E { fn g(self) {} }
    )");
    KASSERT(!r->ok);
    int hits = 0;
    for (const auto &d : r->consumer->diagnostics())
    {
        if (d.id == DiagID::ImplOnNonStruct)
            ++hits;
    }
    KASSERT_EQ(hits, 2);
}

KTEST(sema_rejects_const_ptr_write_and_wrong_dot_arrow)
{
    auto r = analyzeCode(R"(
        struct S { x: i32 }
        fn f(p: const *S, q: *S) {
            p->x = 1;
            let _ = q.x;
        }
    )");
    KASSERT(!r->ok);
    bool sawConst = false, sawArrow = false;
    for (const auto &d : r->consumer->diagnostics())
    {
        if (d.id == DiagID::CannotModifyConstPtr)
            sawConst = true;
        if (d.id == DiagID::UseArrowForPointer)
            sawArrow = true;
    }
    KASSERT(sawConst && sawArrow);
}

KTEST(sema_rejects_behavioral_inference_in_generic)
{
    auto r = analyzeCode("fn add<T>(a: T, b: T) -> T { a + b }");
    KASSERT(!r->ok);
    bool found = false;
    for (const auto &d : r->consumer->diagnostics())
    {
        if (d.id == DiagID::GenericOpUnsupported)
            found = true;
    }
    KASSERT(found);
}

void registerSemaLayoutTests()
{}
