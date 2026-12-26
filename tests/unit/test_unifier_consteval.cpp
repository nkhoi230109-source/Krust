#include "krust/AST/ASTContext.h"
#include "krust/Basic/TargetInfo.h"
#include "krust/Lex/Lexer.h"
#include "krust/Parse/Parser.h"
#include "krust/Sema/Sema.h"
#include "krust/Sema/TypeUnifier.h"
#include "test_harness.h"

using namespace krust;

KTEST(unifier_local_int_and_const_ptr_coercion)
{
    auto target = TargetInfo::fromTripleString("x86_64-unknown-linux-gnu");
    TypeContext tc(target);
    TypeUnifier u(tc);

    TypePtr iv = tc.freshTypeVar(TypeVarKind::Int);
    TypePtr fv = tc.freshTypeVar(TypeVarKind::Float);
    KASSERT(!u.unify(iv, tc.f64Ty()));
    KASSERT(u.unify(iv, tc.i64Ty()));
    KASSERT_EQ(u.resolveFinal(iv), tc.i64Ty());
    KASSERT_EQ(u.resolveFinal(fv), tc.f64Ty());

    TypePtr mp = tc.getPtrType(tc.u8Ty(), false);
    TypePtr cp = tc.getPtrType(tc.u8Ty(), true);
    KASSERT(u.unifyAssignable(mp, cp));
    KASSERT(!u.unifyAssignable(cp, mp));
}

KTEST(unifier_occurs_check)
{
    auto target = TargetInfo::fromTripleString("x86_64-unknown-linux-gnu");
    TypeContext tc(target);
    TypeUnifier u(tc);
    TypePtr a = tc.freshTypeVar(TypeVarKind::Any);
    TypePtr pa = tc.getPtrType(a, false);
    KASSERT(!u.unify(a, pa));
}

KTEST(consteval_enum_autoincrement_and_sizeof)
{
    SourceManager sm;
    auto target = TargetInfo::fromTripleString("x86_64-unknown-linux-gnu");
    DiagnosticsEngine diags(sm, std::make_unique<StoredDiagnosticConsumer>());
    ASTContext ctx(target);
    auto fid = sm.addMemoryBuffer("ce.kr", R"(
        const BASE: i32 = 10;
        enum Code: i32 {
            A = BASE,
            B,
            C = -5,
            D,
        }
        struct Pair { a: i32, b: i64 }
        const PAIR_SZ: usize = sizeof(Pair);
        const B_OFF: usize = offsetof(Pair, b);
    )");
    Lexer lex(fid, sm, diags);
    Parser p(lex.lexAll(), fid, ctx, diags);
    auto *tu = p.parseTranslationUnit();
    Sema sema(ctx, sm, diags);
    KASSERT(sema.analyze(tu));
    auto *ed = tu->decls[1]->enumDecl;
    KASSERT_EQ(static_cast<long long>(ed->variants[0].resolvedValue), 10LL);
    KASSERT_EQ(static_cast<long long>(ed->variants[1].resolvedValue), 11LL);
    KASSERT_EQ(static_cast<long long>(ed->variants[2].resolvedValue), -5LL);
    KASSERT_EQ(static_cast<long long>(ed->variants[3].resolvedValue), -4LL);
    KASSERT_EQ(static_cast<uint64_t>(tu->decls[3]->constDecl->resolvedIntVal), 16ULL);
    KASSERT_EQ(static_cast<uint64_t>(tu->decls[4]->constDecl->resolvedIntVal), 8ULL);
}

void registerUnifierConstEvalTests()
{}
