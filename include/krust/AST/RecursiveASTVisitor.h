#pragma once

#include "krust/AST/AST.h"

namespace krust {

// Clang-inspired CRTP AST visitor for easy extension (lints, analyzers, formatters, LSP)
template <typename Derived>
class RecursiveASTVisitor {
public:
    Derived &derived() { return *static_cast<Derived *>(this); }

    bool traverseTranslationUnit(TranslationUnit *tu) {
        if (!tu) return true;
        for (Decl *d : tu->decls) {
            if (!derived().traverseDecl(d)) return false;
        }
        return true;
    }

    bool traverseDecl(Decl *d) {
        if (!d) return true;
        switch (d->kind) {
            case DeclKind::Import: return derived().visitImportDecl(d->importDecl);
            case DeclKind::Struct: return derived().traverseStructDecl(d->structDecl);
            case DeclKind::Union: return derived().traverseUnionDecl(d->unionDecl);
            case DeclKind::Enum: return derived().traverseEnumDecl(d->enumDecl);
            case DeclKind::TypeAlias: return derived().visitTypeAliasDecl(d->typeAliasDecl);
            case DeclKind::Const: return derived().traverseConstDecl(d->constDecl);
            case DeclKind::Static: return derived().traverseStaticDecl(d->staticDecl);
            case DeclKind::Function: return derived().traverseFnDecl(d->fnDecl);
            case DeclKind::Impl: return derived().traverseImplBlock(d->implBlock);
            case DeclKind::ExternBlock: return derived().traverseExternBlock(d->externBlock);
        }
        return true;
    }

    bool traverseStructDecl(StructDecl *s) {
        return derived().visitStructDecl(s);
    }
    bool traverseUnionDecl(UnionDecl *u) {
        return derived().visitUnionDecl(u);
    }
    bool traverseEnumDecl(EnumDecl *e) {
        if (!derived().visitEnumDecl(e)) return false;
        for (auto &v : e->variants) {
            if (v.valueExpr && !derived().traverseExpr(v.valueExpr)) return false;
        }
        return true;
    }
    bool traverseConstDecl(ConstDecl *c) {
        if (!derived().visitConstDecl(c)) return false;
        return c->valueExpr ? derived().traverseExpr(c->valueExpr) : true;
    }
    bool traverseStaticDecl(StaticDecl *s) {
        if (!derived().visitStaticDecl(s)) return false;
        return s->initExpr ? derived().traverseExpr(s->initExpr) : true;
    }
    bool traverseFnDecl(FnDecl *f) {
        if (!derived().visitFnDecl(f)) return false;
        return f->body ? derived().traverseExpr(f->body) : true;
    }
    bool traverseMethodDecl(MethodDecl *m) {
        if (!derived().visitMethodDecl(m)) return false;
        return m->body ? derived().traverseExpr(m->body) : true;
    }
    bool traverseImplBlock(ImplBlock *impl) {
        if (!derived().visitImplBlock(impl)) return false;
        for (MethodDecl *m : impl->methods) {
            if (!derived().traverseMethodDecl(m)) return false;
        }
        return true;
    }
    bool traverseExternBlock(ExternBlock *eb) {
        if (!derived().visitExternBlock(eb)) return false;
        for (StaticDecl *s : eb->statics) {
            if (!derived().traverseStaticDecl(s)) return false;
        }
        for (FnDecl *f : eb->functions) {
            if (!derived().traverseFnDecl(f)) return false;
        }
        return true;
    }

    bool traverseStmt(Stmt *s) {
        if (!s) return true;
        if (!derived().visitStmt(s)) return false;
        switch (s->kind) {
            case StmtKind::Let:
                return s->initExpr ? derived().traverseExpr(s->initExpr) : true;
            case StmtKind::Return:
            case StmtKind::Break:
            case StmtKind::Expr:
                return s->expr ? derived().traverseExpr(s->expr) : true;
            case StmtKind::ConstItem:
                return derived().traverseConstDecl(s->constDecl);
            case StmtKind::Continue:
            case StmtKind::Empty:
                return true;
        }
        return true;
    }

    bool traverseExpr(Expr *e) {
        if (!e) return true;
        if (!derived().visitExpr(e)) return false;
        switch (e->kind) {
            case ExprKind::Unary:
            case ExprKind::Cast:
            case ExprKind::Paren:
            case ExprKind::VaEnd:
            case ExprKind::VaArg:
                return derived().traverseExpr(e->lhs);
            case ExprKind::Binary:
            case ExprKind::Index:
            case ExprKind::VaStart:
            case ExprKind::VaCopy:
                return derived().traverseExpr(e->lhs) && derived().traverseExpr(e->rhs);
            case ExprKind::Call:
                if (!derived().traverseExpr(e->callee)) return false;
                for (Expr *a : e->args) if (!derived().traverseExpr(a)) return false;
                return true;
            case ExprKind::Member:
                return derived().traverseExpr(e->lhs);
            case ExprKind::MethodCall:
                if (!derived().traverseExpr(e->lhs)) return false;
                for (Expr *a : e->args) if (!derived().traverseExpr(a)) return false;
                return true;
            case ExprKind::StructInit:
                for (auto &fi : e->fieldInits) if (!derived().traverseExpr(fi.value)) return false;
                return true;
            case ExprKind::ArrayInit:
                for (Expr *el : e->elements) if (!derived().traverseExpr(el)) return false;
                return true;
            case ExprKind::ArrayRepeat:
                return derived().traverseExpr(e->lhs) && derived().traverseExpr(e->repeatCount);
            case ExprKind::SizeOf:
            case ExprKind::AlignOf:
                return e->queryExpr ? derived().traverseExpr(e->queryExpr) : true;
            case ExprKind::Block:
                for (Stmt *st : e->stmts) if (!derived().traverseStmt(st)) return false;
                return e->tailExpr ? derived().traverseExpr(e->tailExpr) : true;
            case ExprKind::If:
                if (!derived().traverseExpr(e->cond)) return false;
                if (!derived().traverseExpr(e->thenBranch)) return false;
                return e->elseBranch ? derived().traverseExpr(e->elseBranch) : true;
            case ExprKind::While:
                return derived().traverseExpr(e->cond) && derived().traverseExpr(e->thenBranch);
            case ExprKind::Loop:
                return derived().traverseExpr(e->thenBranch);
            case ExprKind::Match:
                if (!derived().traverseExpr(e->scrutinee)) return false;
                for (auto &arm : e->arms) {
                    if (arm.body && !derived().traverseExpr(arm.body)) return false;
                }
                return true;
            case ExprKind::IntLit:
            case ExprKind::FloatLit:
            case ExprKind::BoolLit:
            case ExprKind::ByteLit:
            case ExprKind::CStringLit:
            case ExprKind::Null:
            case ExprKind::Path:
            case ExprKind::OffsetOf:
                return true;
        }
        return true;
    }

    // Default visitor hooks (override in Derived)
    bool visitImportDecl(ImportDecl *) { return true; }
    bool visitStructDecl(StructDecl *) { return true; }
    bool visitUnionDecl(UnionDecl *) { return true; }
    bool visitEnumDecl(EnumDecl *) { return true; }
    bool visitTypeAliasDecl(TypeAliasDecl *) { return true; }
    bool visitConstDecl(ConstDecl *) { return true; }
    bool visitStaticDecl(StaticDecl *) { return true; }
    bool visitFnDecl(FnDecl *) { return true; }
    bool visitMethodDecl(MethodDecl *) { return true; }
    bool visitImplBlock(ImplBlock *) { return true; }
    bool visitExternBlock(ExternBlock *) { return true; }
    bool visitStmt(Stmt *) { return true; }
    bool visitExpr(Expr *) { return true; }
};

} // namespace krust
