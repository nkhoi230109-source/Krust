#include "krust/AST/ASTPrinter.h"

#include <algorithm>

namespace krust
{

namespace
{
std::string u128Str(KrustU128 v)
{
    if (v == 0)
        return "0";
    std::string s;
    while (v > 0)
    {
        s.push_back(static_cast<char>('0' + (v % 10)));
        v /= 10;
    }
    std::reverse(s.begin(), s.end());
    return s;
}
} // namespace

ASTPrinter::ASTPrinter(std::ostream &os, bool showTypes) : os_(os), showTypes_(showTypes)
{}

void ASTPrinter::pad(int indent)
{
    for (int i = 0; i < indent; ++i)
        os_ << "  ";
}

void ASTPrinter::printAttrs(const std::vector<Attribute> &attrs, int indent)
{
    for (const auto &a : attrs)
    {
        pad(indent);
        os_ << "#[" << a.name;
        if (a.hasEqValue)
        {
            os_ << " = " << (a.eqIsString ? ("\"" + a.eqStrVal + "\"") : u128Str(a.eqIntVal));
        }
        else if (!a.args.empty())
        {
            os_ << "(";
            for (size_t i = 0; i < a.args.size(); ++i)
            {
                if (i > 0)
                    os_ << ", ";
                const auto &arg = a.args[i];
                if (arg.isString)
                    os_ << "\"" << arg.strVal << "\"";
                else if (arg.isInt)
                    os_ << u128Str(arg.intVal);
                else
                    os_ << arg.ident;
            }
            os_ << ")";
        }
        os_ << "]\n";
    }
}

void ASTPrinter::printTypeExpr(const TypeExpr *t)
{
    if (!t)
    {
        os_ << "<none>";
        return;
    }
    switch (t->kind)
    {
    case TypeExprKind::Unit:
        os_ << "()";
        break;
    case TypeExprKind::Ptr:
        os_ << "*";
        printTypeExpr(t->pointee);
        break;
    case TypeExprKind::ConstPtr:
        os_ << "const *";
        printTypeExpr(t->pointee);
        break;
    case TypeExprKind::Array:
        os_ << "[";
        printTypeExpr(t->elemType);
        os_ << "; <expr>]";
        break;
    case TypeExprKind::FnPtr:
        if (t->abi == AbiKind::C)
            os_ << "extern \"C\" ";
        os_ << "fn(";
        for (size_t i = 0; i < t->paramTypes.size(); ++i)
        {
            if (i > 0)
                os_ << ", ";
            printTypeExpr(t->paramTypes[i]);
        }
        if (t->isVariadic)
            os_ << (t->paramTypes.empty() ? "..." : ", ...");
        os_ << ")";
        if (t->retType)
        {
            os_ << " -> ";
            printTypeExpr(t->retType);
        }
        break;
    case TypeExprKind::Named:
        for (size_t i = 0; i < t->path.size(); ++i)
        {
            if (i > 0)
                os_ << "::";
            os_ << t->path[i].name;
            if (!t->path[i].genericArgs.empty())
            {
                os_ << "<";
                for (size_t j = 0; j < t->path[i].genericArgs.size(); ++j)
                {
                    if (j > 0)
                        os_ << ", ";
                    const auto &ga = t->path[i].genericArgs[j];
                    if (ga.isConst)
                        os_ << "<const>";
                    else
                        printTypeExpr(ga.typeArg);
                }
                os_ << ">";
            }
        }
        break;
    }
}

void ASTPrinter::print(const TranslationUnit &tu)
{
    os_ << "TranslationUnit\n";
    for (const Decl *d : tu.decls)
    {
        printDecl(d, 1);
    }
    if (showTypes_ && !tu.instantiatedFns.empty())
    {
        os_ << "  [MonomorphizedFunctions]\n";
        for (const FnDecl *f : tu.instantiatedFns)
        {
            pad(2);
            os_ << "FnDecl " << f->symbolName << " : " << (f->resolvedFnType ? f->resolvedFnType->toString() : "?")
                << "\n";
        }
    }
    if (showTypes_ && !tu.instantiatedMethods.empty())
    {
        os_ << "  [MonomorphizedMethods]\n";
        for (const MethodDecl *m : tu.instantiatedMethods)
        {
            pad(2);
            os_ << "MethodDecl " << m->symbolName << " : " << (m->resolvedFnType ? m->resolvedFnType->toString() : "?")
                << "\n";
        }
    }
}

void ASTPrinter::printDecl(const Decl *d, int indent)
{
    if (!d)
        return;
    switch (d->kind)
    {
    case DeclKind::Import:
        pad(indent);
        os_ << "ImportDecl \"" << d->importDecl->path << "\"\n";
        break;
    case DeclKind::Struct: {
        auto *s = d->structDecl;
        printAttrs(s->rawAttrs, indent);
        pad(indent);
        os_ << "StructDecl " << s->name;
        if (!s->genericParams.empty())
        {
            os_ << "<";
            for (size_t i = 0; i < s->genericParams.size(); ++i)
            {
                if (i > 0)
                    os_ << ", ";
                if (s->genericParams[i].isConst)
                    os_ << "const ";
                os_ << s->genericParams[i].name;
            }
            os_ << ">";
        }
        if (s->isOpaque)
        {
            os_ << " [opaque]\n";
            break;
        }
        if (showTypes_ && s->layoutComputed)
        {
            os_ << " [size=" << s->layout.size << ", align=" << s->layout.align << "]";
        }
        os_ << "\n";
        for (const auto &f : s->fields)
        {
            if (f.isAnonymous && f.anonStruct)
            {
                Decl tmp;
                tmp.kind = DeclKind::Struct;
                tmp.structDecl = f.anonStruct;
                printDecl(&tmp, indent + 1);
            }
            else if (f.isAnonymous && f.anonUnion)
            {
                Decl tmp;
                tmp.kind = DeclKind::Union;
                tmp.unionDecl = f.anonUnion;
                printDecl(&tmp, indent + 1);
            }
            else
            {
                pad(indent + 1);
                os_ << "Field " << f.name << ": ";
                printTypeExpr(f.type);
                if (showTypes_ && f.resolvedType)
                    os_ << "  ; " << f.resolvedType->toString();
                os_ << "\n";
            }
        }
        break;
    }
    case DeclKind::Union: {
        auto *u = d->unionDecl;
        printAttrs(u->rawAttrs, indent);
        pad(indent);
        os_ << "UnionDecl " << u->name;
        if (u->isOpaque)
        {
            os_ << " [opaque]\n";
            break;
        }
        if (showTypes_ && u->layoutComputed)
        {
            os_ << " [size=" << u->layout.size << ", align=" << u->layout.align << "]";
        }
        os_ << "\n";
        for (const auto &f : u->fields)
        {
            if (f.isAnonymous && f.anonStruct)
            {
                Decl tmp;
                tmp.kind = DeclKind::Struct;
                tmp.structDecl = f.anonStruct;
                printDecl(&tmp, indent + 1);
            }
            else if (f.isAnonymous && f.anonUnion)
            {
                Decl tmp;
                tmp.kind = DeclKind::Union;
                tmp.unionDecl = f.anonUnion;
                printDecl(&tmp, indent + 1);
            }
            else
            {
                pad(indent + 1);
                os_ << "Field " << f.name << ": ";
                printTypeExpr(f.type);
                os_ << "\n";
            }
        }
        break;
    }
    case DeclKind::Enum: {
        auto *e = d->enumDecl;
        printAttrs(e->rawAttrs, indent);
        pad(indent);
        os_ << "EnumDecl " << e->name << ": ";
        printTypeExpr(e->underlyingType);
        os_ << "\n";
        for (const auto &v : e->variants)
        {
            pad(indent + 1);
            os_ << "Variant " << v.name;
            if (showTypes_)
                os_ << " = " << static_cast<long long>(v.resolvedValue);
            os_ << "\n";
        }
        break;
    }
    case DeclKind::TypeAlias: {
        auto *ta = d->typeAliasDecl;
        pad(indent);
        os_ << "TypeAlias " << ta->name << " = ";
        printTypeExpr(ta->targetType);
        os_ << "\n";
        break;
    }
    case DeclKind::Const: {
        auto *c = d->constDecl;
        pad(indent);
        os_ << "ConstDecl " << c->name << ": ";
        printTypeExpr(c->type);
        os_ << "\n";
        printExpr(c->valueExpr, indent + 1);
        break;
    }
    case DeclKind::Static: {
        auto *s = d->staticDecl;
        printAttrs(s->rawAttrs, indent);
        pad(indent);
        os_ << (s->isExtern ? "ExternStaticDecl " : "StaticDecl ") << s->name << ": ";
        printTypeExpr(s->type);
        os_ << "\n";
        if (s->initExpr)
            printExpr(s->initExpr, indent + 1);
        break;
    }
    case DeclKind::Function: {
        auto *f = d->fnDecl;
        printAttrs(f->rawAttrs, indent);
        pad(indent);
        if (f->abi == AbiKind::C)
            os_ << "extern \"C\" ";
        os_ << "FnDecl " << f->name << "(";
        for (size_t i = 0; i < f->params.size(); ++i)
        {
            if (i > 0)
                os_ << ", ";
            os_ << f->params[i].name << ": ";
            printTypeExpr(f->params[i].type);
        }
        if (f->isVariadic)
            os_ << (f->params.empty() ? "..." : ", ...");
        os_ << ")";
        if (f->retType)
        {
            os_ << " -> ";
            printTypeExpr(f->retType);
        }
        if (showTypes_ && f->resolvedFnType)
            os_ << "  ; " << f->resolvedFnType->toString();
        os_ << "\n";
        if (f->body)
            printExpr(f->body, indent + 1);
        break;
    }
    case DeclKind::Impl: {
        auto *impl = d->implBlock;
        pad(indent);
        os_ << "ImplBlock ";
        printTypeExpr(impl->targetType);
        os_ << "\n";
        for (const MethodDecl *m : impl->methods)
        {
            pad(indent + 1);
            os_ << "MethodDecl " << m->name << "(";
            if (m->receiver == ReceiverKind::SelfValue)
                os_ << "self";
            else if (m->receiver == ReceiverKind::SelfPtr)
                os_ << "*self";
            for (size_t i = 0; i < m->params.size(); ++i)
            {
                if (i > 0 || m->receiver != ReceiverKind::None)
                    os_ << ", ";
                os_ << m->params[i].name << ": ";
                printTypeExpr(m->params[i].type);
            }
            os_ << ")";
            if (m->retType)
            {
                os_ << " -> ";
                printTypeExpr(m->retType);
            }
            os_ << "\n";
            if (m->body)
                printExpr(m->body, indent + 2);
        }
        break;
    }
    case DeclKind::ExternBlock: {
        auto *eb = d->externBlock;
        printAttrs(eb->rawAttrs, indent);
        pad(indent);
        os_ << "ExternBlock \"C\"\n";
        for (const StaticDecl *s : eb->statics)
        {
            pad(indent + 1);
            os_ << "ExternStatic " << s->name << ": ";
            printTypeExpr(s->type);
            os_ << "\n";
        }
        for (const FnDecl *f : eb->functions)
        {
            pad(indent + 1);
            os_ << "ExternFn " << f->name << "(";
            for (size_t i = 0; i < f->params.size(); ++i)
            {
                if (i > 0)
                    os_ << ", ";
                os_ << f->params[i].name << ": ";
                printTypeExpr(f->params[i].type);
            }
            if (f->isVariadic)
                os_ << (f->params.empty() ? "..." : ", ...");
            os_ << ")";
            if (f->retType)
            {
                os_ << " -> ";
                printTypeExpr(f->retType);
            }
            os_ << "\n";
        }
        break;
    }
    }
}

void ASTPrinter::printStmt(const Stmt *s, int indent)
{
    if (!s)
        return;
    pad(indent);
    switch (s->kind)
    {
    case StmtKind::Let:
        os_ << "LetStmt " << (s->isWildcard ? "_" : s->varName);
        if (showTypes_ && s->resolvedVarType)
            os_ << " : " << s->resolvedVarType->toString();
        os_ << "\n";
        if (s->initExpr)
            printExpr(s->initExpr, indent + 1);
        break;
    case StmtKind::Return:
        os_ << "ReturnStmt\n";
        if (s->expr)
            printExpr(s->expr, indent + 1);
        break;
    case StmtKind::Break:
        os_ << "BreakStmt\n";
        if (s->expr)
            printExpr(s->expr, indent + 1);
        break;
    case StmtKind::Continue:
        os_ << "ContinueStmt\n";
        break;
    case StmtKind::Expr:
        os_ << "ExprStmt\n";
        printExpr(s->expr, indent + 1);
        break;
    case StmtKind::ConstItem:
        os_ << "ConstItem " << s->constDecl->name << "\n";
        printExpr(s->constDecl->valueExpr, indent + 1);
        break;
    case StmtKind::Empty:
        os_ << "EmptyStmt\n";
        break;
    }
}

void ASTPrinter::printExpr(const Expr *e, int indent)
{
    if (!e)
        return;
    pad(indent);
    auto suffix = [&]() {
        if (showTypes_ && e->resolvedType)
            os_ << "  : " << e->resolvedType->toString();
        os_ << "\n";
    };
    switch (e->kind)
    {
    case ExprKind::IntLit:
        os_ << "IntLit " << u128Str(e->intVal);
        if (!e->numSuffix.empty())
            os_ << e->numSuffix;
        suffix();
        break;
    case ExprKind::FloatLit:
        os_ << "FloatLit " << e->floatVal;
        suffix();
        break;
    case ExprKind::BoolLit:
        os_ << "BoolLit " << (e->boolVal ? "true" : "false");
        suffix();
        break;
    case ExprKind::ByteLit:
        os_ << "ByteLit " << static_cast<unsigned>(e->byteVal);
        suffix();
        break;
    case ExprKind::CStringLit:
        os_ << "CStringLit \"" << e->strVal << "\"";
        suffix();
        break;
    case ExprKind::Null:
        os_ << "NullExpr";
        suffix();
        break;
    case ExprKind::Path:
        os_ << "Path ";
        for (size_t i = 0; i < e->path.size(); ++i)
        {
            if (i > 0)
                os_ << "::";
            os_ << e->path[i].name;
        }
        suffix();
        break;
    case ExprKind::Unary:
        os_ << "Unary '" << tokenKindName(e->op) << "'";
        suffix();
        printExpr(e->lhs, indent + 1);
        break;
    case ExprKind::Binary:
        os_ << "Binary '" << tokenKindName(e->op) << "'";
        suffix();
        printExpr(e->lhs, indent + 1);
        printExpr(e->rhs, indent + 1);
        break;
    case ExprKind::Cast:
        os_ << "Cast as ";
        printTypeExpr(e->castType);
        suffix();
        printExpr(e->lhs, indent + 1);
        break;
    case ExprKind::Call:
        os_ << "CallExpr";
        suffix();
        printExpr(e->callee, indent + 1);
        for (const Expr *a : e->args)
            printExpr(a, indent + 1);
        break;
    case ExprKind::Member:
        os_ << "Member " << (e->isArrow ? "->" : ".") << e->memberName;
        suffix();
        printExpr(e->lhs, indent + 1);
        break;
    case ExprKind::MethodCall:
        os_ << "MethodCall " << (e->isArrow ? "->" : ".") << e->memberName;
        suffix();
        printExpr(e->lhs, indent + 1);
        for (const Expr *a : e->args)
            printExpr(a, indent + 1);
        break;
    case ExprKind::Index:
        os_ << "IndexExpr";
        suffix();
        printExpr(e->lhs, indent + 1);
        printExpr(e->rhs, indent + 1);
        break;
    case ExprKind::StructInit:
        os_ << "StructInit ";
        for (size_t i = 0; i < e->path.size(); ++i)
        {
            if (i > 0)
                os_ << "::";
            os_ << e->path[i].name;
        }
        suffix();
        for (const auto &fi : e->fieldInits)
        {
            pad(indent + 1);
            os_ << fi.name << ":\n";
            printExpr(fi.value, indent + 2);
        }
        break;
    case ExprKind::ArrayInit:
        os_ << "ArrayInit";
        suffix();
        for (const Expr *el : e->elements)
            printExpr(el, indent + 1);
        break;
    case ExprKind::ArrayRepeat:
        os_ << "ArrayRepeat";
        suffix();
        printExpr(e->lhs, indent + 1);
        printExpr(e->repeatCount, indent + 1);
        break;
    case ExprKind::SizeOf:
        os_ << "SizeOf";
        suffix();
        break;
    case ExprKind::AlignOf:
        os_ << "AlignOf";
        suffix();
        break;
    case ExprKind::OffsetOf:
        os_ << "OffsetOf ." << e->offsetofField;
        suffix();
        break;
    case ExprKind::VaStart:
        os_ << "VaStart";
        suffix();
        printExpr(e->lhs, indent + 1);
        printExpr(e->rhs, indent + 1);
        break;
    case ExprKind::VaArg:
        os_ << "VaArg";
        suffix();
        printExpr(e->lhs, indent + 1);
        break;
    case ExprKind::VaCopy:
        os_ << "VaCopy";
        suffix();
        printExpr(e->lhs, indent + 1);
        printExpr(e->rhs, indent + 1);
        break;
    case ExprKind::VaEnd:
        os_ << "VaEnd";
        suffix();
        printExpr(e->lhs, indent + 1);
        break;
    case ExprKind::Block:
        os_ << "Block";
        suffix();
        for (const Stmt *st : e->stmts)
            printStmt(st, indent + 1);
        if (e->tailExpr)
            printExpr(e->tailExpr, indent + 1);
        break;
    case ExprKind::If:
        os_ << "IfExpr";
        suffix();
        printExpr(e->cond, indent + 1);
        printExpr(e->thenBranch, indent + 1);
        if (e->elseBranch)
            printExpr(e->elseBranch, indent + 1);
        break;
    case ExprKind::While:
        os_ << "WhileExpr";
        suffix();
        printExpr(e->cond, indent + 1);
        printExpr(e->thenBranch, indent + 1);
        break;
    case ExprKind::Loop:
        os_ << "LoopExpr";
        suffix();
        printExpr(e->thenBranch, indent + 1);
        break;
    case ExprKind::Match:
        os_ << "MatchExpr";
        suffix();
        printExpr(e->scrutinee, indent + 1);
        for (const auto &arm : e->arms)
        {
            pad(indent + 1);
            os_ << "Arm\n";
            printExpr(arm.body, indent + 2);
        }
        break;
    case ExprKind::Paren:
        printExpr(e->lhs, indent);
        break;
    }
}

} // namespace krust
