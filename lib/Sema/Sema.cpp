#include "krust/Sema/Sema.h"
#include "krust/Lex/Lexer.h"
#include "krust/Parse/Parser.h"

#include <algorithm>
#include <filesystem>
#include <set>

namespace krust
{

namespace
{

bool isPromotedVarArgType(TypePtr t)
{
    if (!t)
        return false;
    if (t->isBool())
        return true;
    if (t->isInt() && t->bitWidth < 32)
        return true;
    if (t->isEnum() && t->enumDecl && t->enumDecl->resolvedUnderlyingType &&
        t->enumDecl->resolvedUnderlyingType->isInt() && t->enumDecl->resolvedUnderlyingType->bitWidth < 32)
    {
        return true;
    }
    if (t->isFloat() && t->bitWidth == 32)
        return true;
    return false;
}

bool isCompoundAssign(TokenKind op)
{
    return isAssignOp(op) && op != TokenKind::Eq;
}

TokenKind compoundBaseOp(TokenKind op)
{
    switch (op)
    {
    case TokenKind::PlusEq:
        return TokenKind::Plus;
    case TokenKind::MinusEq:
        return TokenKind::Minus;
    case TokenKind::StarEq:
        return TokenKind::Star;
    case TokenKind::SlashEq:
        return TokenKind::Slash;
    case TokenKind::PercentEq:
        return TokenKind::Percent;
    case TokenKind::AmpEq:
        return TokenKind::Amp;
    case TokenKind::PipeEq:
        return TokenKind::Pipe;
    case TokenKind::CaretEq:
        return TokenKind::Caret;
    case TokenKind::ShlEq:
        return TokenKind::Shl;
    case TokenKind::ShrEq:
        return TokenKind::Shr;
    default:
        return op;
    }
}

bool isComparisonOp(TokenKind op)
{
    switch (op)
    {
    case TokenKind::EqEq:
    case TokenKind::BangEq:
    case TokenKind::Lt:
    case TokenKind::LtEq:
    case TokenKind::Gt:
    case TokenKind::GtEq:
        return true;
    default:
        return false;
    }
}

std::string pathToString(const std::vector<PathSegment> &segs)
{
    std::string s;
    for (size_t i = 0; i < segs.size(); ++i)
    {
        if (i > 0)
            s += "::";
        s += segs[i].name;
    }
    return s;
}

bool isIntOrIntVar(TypePtr t, const TypeUnifier &u)
{
    t = u.resolve(t);
    if (!t)
        return false;
    if (t->isInt())
        return true;
    return t->isTypeVar() && t->typeVarKind == TypeVarKind::Int;
}

bool isFloatOrFloatVar(TypePtr t, const TypeUnifier &u)
{
    t = u.resolve(t);
    if (!t)
        return false;
    if (t->isFloat())
        return true;
    return t->isTypeVar() && t->typeVarKind == TypeVarKind::Float;
}

bool isLiteralLike(const Expr *e)
{
    while (e)
    {
        if (e->kind == ExprKind::Paren)
        {
            e = e->lhs;
            continue;
        }
        if (e->kind == ExprKind::Unary && (e->op == TokenKind::Minus || e->op == TokenKind::Bang))
        {
            e = e->lhs;
            continue;
        }
        return e->kind == ExprKind::IntLit || e->kind == ExprKind::FloatLit;
    }
    return false;
}

bool exprDiverges(const Expr *e)
{
    if (!e)
        return false;
    if (e->kind == ExprKind::If)
    {
        return e->elseBranch && exprDiverges(e->thenBranch) && exprDiverges(e->elseBranch);
    }
    if (e->kind == ExprKind::Block)
    {
        if (!e->tailExpr && !e->stmts.empty())
        {
            const Stmt *last = e->stmts.back();
            if (last->kind == StmtKind::Return || last->kind == StmtKind::Break || last->kind == StmtKind::Continue)
            {
                return true;
            }
            if (last->kind == StmtKind::Expr)
                return exprDiverges(last->expr);
        }
        if (e->tailExpr)
            return exprDiverges(e->tailExpr);
    }
    return false;
}

} // namespace

Sema::Sema(ASTContext &ctx, SourceManager &sm, DiagnosticsEngine &diags)
    : ctx_(ctx), sm_(sm), diags_(diags), layout_(ctx.types(), diags)
{}

// ---------------------------------------------------------------------------
// Top-level driver
// ---------------------------------------------------------------------------

bool Sema::analyze(TranslationUnit *tu)
{
    if (!tu)
        return false;

    // Seed import stack with main file to detect self-import cycles
    std::string mainPath(sm_.getFilePath(tu->mainFileID));
    std::string mainCanon = SourceManager::canonicalizePath(mainPath);
    importedPaths_.insert(mainCanon);
    importStack_.push_back(mainCanon);

    resolveImports(tu);
    collectTopLevelDecls(tu);
    resolveAggregateHeaders(tu);
    resolveStaticAndConstHeaders(tu);
    resolveFnAndImplHeaders(tu);
    checkRedeclarations();
    computeLayoutsAndConsts(tu);

    // Pass 4: Check non-generic function and method bodies
    for (FnDecl *fn : allFns_)
    {
        if (fn->isGeneric() || fn->isImported || !fn->body)
            continue;
        checkFnBody(fn);
    }
    for (ImplBlock *impl : allImpls_)
    {
        if (!impl->resolvedStruct || impl->resolvedStruct->isGeneric() || !impl->genericParams.empty())
        {
            continue;
        }
        for (MethodDecl *m : impl->methods)
        {
            if (m->isGeneric() || m->isImported || !m->body)
                continue;
            checkMethodBody(m);
        }
    }

    // Pass 5: Drain Monomorphizer worklist (handles transitive generics)
    processMonomorphizationQueue(tu);

    // Pass 6: Sanity-check uninstantiated generic template bodies (disallow behavioral inference)
    for (FnDecl *fn : allFns_)
    {
        if (!fn->isGeneric() || fn->isImported || !fn->body)
            continue;
        checkFnBody(fn);
    }
    for (ImplBlock *impl : allImpls_)
    {
        if (!impl->resolvedStruct)
            continue;
        bool isGenImpl = impl->resolvedStruct->isGeneric() || !impl->genericParams.empty();
        for (MethodDecl *m : impl->methods)
        {
            if (m->isImported || !m->body)
                continue;
            if (!isGenImpl && !m->isGeneric())
                continue;
            checkMethodBody(m);
        }
    }

    // Validate main signature if defined in this TU
    for (FnDecl *fn : allFns_)
    {
        if (!fn->isImported && fn->name == "main")
        {
            validateMainFn(fn);
        }
    }

    tu->instantiatedFns = mono_.allFnInsts();
    tu->instantiatedMethods = mono_.allMethodInsts();
    tu->instantiatedAggregates = mono_.aggregates();
    return !diags_.hasErrors();
}

// ---------------------------------------------------------------------------
// Imports
// ---------------------------------------------------------------------------

void Sema::resolveImports(TranslationUnit *tu)
{
    // Snapshot initial decl list so appended imported decls are processed cleanly
    std::vector<Decl *> initial = tu->decls;
    for (Decl *d : initial)
    {
        if (d->kind == DeclKind::Import && d->importDecl)
        {
            loadImportedFile(d->importDecl->path, d->sourceFileID, d->importDecl->pathRange, tu);
        }
    }
}

void Sema::loadImportedFile(const std::string &importPath, FileID fromFile, SourceRange range, TranslationUnit *tu)
{
    std::filesystem::path baseDir = std::filesystem::path(sm_.getFilePath(fromFile)).parent_path();
    std::filesystem::path target = std::filesystem::path(importPath);
    if (target.is_relative())
    {
        std::error_code ec;
        std::filesystem::path candidate = baseDir.empty() ? target : (baseDir / target);
        if (!std::filesystem::exists(candidate, ec))
        {
            for (const auto &dir : importPaths_)
            {
                std::filesystem::path alt = std::filesystem::path(dir) / target;
                if (std::filesystem::exists(alt, ec))
                {
                    candidate = alt;
                    break;
                }
            }
        }
        target = candidate;
    }
    std::string canon = SourceManager::canonicalizePath(target.string());

    if (std::find(importStack_.begin(), importStack_.end(), canon) != importStack_.end())
    {
        diags_.error(DiagID::ImportCycle, range, "import cycle detected for '" + importPath + "'");
        return;
    }
    if (importedPaths_.count(canon))
    {
        return; // already loaded
    }

    std::string err;
    auto fidOpt = sm_.loadFile(target.string(), &err);
    if (!fidOpt)
    {
        diags_.error(DiagID::FileNotFound, range, "failed to import '" + importPath + "': " + err);
        return;
    }

    importedPaths_.insert(canon);
    importStack_.push_back(canon);
    tu->importedFiles.push_back(canon);

    Lexer lexer(*fidOpt, sm_, diags_);
    auto tokens = lexer.lexAll();
    Parser parser(std::move(tokens), *fidOpt, ctx_, diags_);
    TranslationUnit *importedTU = parser.parseTranslationUnit();

    for (Decl *d : importedTU->decls)
    {
        if (d->kind == DeclKind::Import && d->importDecl)
        {
            loadImportedFile(d->importDecl->path, *fidOpt, d->importDecl->pathRange, tu);
            continue;
        }
        // Check #[local] — local items stay private to their defining file
        bool isLocal = false;
        const std::vector<Attribute> *rawAttrs = nullptr;
        switch (d->kind)
        {
        case DeclKind::Function:
            rawAttrs = &d->fnDecl->rawAttrs;
            break;
        case DeclKind::Static:
            rawAttrs = &d->staticDecl->rawAttrs;
            break;
        case DeclKind::Const:
            rawAttrs = &d->constDecl->rawAttrs;
            break;
        default:
            break;
        }
        if (rawAttrs)
        {
            for (const auto &a : *rawAttrs)
            {
                if (a.name == "local")
                    isLocal = true;
            }
        }
        if (isLocal)
            continue;

        d->isImported = true;
        if (d->kind == DeclKind::Function)
            d->fnDecl->isImported = true;
        if (d->kind == DeclKind::Static)
            d->staticDecl->isImported = true;
        if (d->kind == DeclKind::Impl)
        {
            for (MethodDecl *m : d->implBlock->methods)
                m->isImported = true;
        }
        tu->decls.push_back(d);
    }

    importStack_.pop_back();
}

// ---------------------------------------------------------------------------
// Attributes
// ---------------------------------------------------------------------------

DeclAttrs Sema::processAttrs(const std::vector<Attribute> &raw, const char *targetKind, bool allowRepr, bool allowLink,
                             bool allowLocal, bool allowTLS, bool allowExport, bool allowInline)
{
    DeclAttrs out;
    for (const auto &a : raw)
    {
        if (a.name == "repr")
        {
            if (!allowRepr)
            {
                diags_.error(DiagID::InvalidAttrTarget, a.range,
                             std::string("#[repr(...)] is not allowed on ") + targetKind);
                continue;
            }
            for (const auto &arg : a.args)
            {
                if (arg.ident == "C")
                {
                    out.reprC = true;
                }
                else if (arg.ident == "packed")
                {
                    out.isPacked = true;
                    if (!arg.nested.empty() && arg.nested[0].isInt)
                    {
                        uint64_t n = static_cast<uint64_t>(arg.nested[0].intVal);
                        if (!LayoutCalculator::isPowerOfTwo(n))
                        {
                            diags_.error(DiagID::InvalidPackedValue, a.range,
                                         "#[packed(N)] alignment must be a power of two");
                        }
                        else
                        {
                            out.packedAlign = n;
                        }
                    }
                }
                else if (arg.ident == "align" && !arg.nested.empty() && arg.nested[0].isInt)
                {
                    uint64_t n = static_cast<uint64_t>(arg.nested[0].intVal);
                    if (!LayoutCalculator::isPowerOfTwo(n))
                    {
                        diags_.error(DiagID::InvalidAlignValue, a.range,
                                     "#[align(N)] alignment must be a power of two");
                    }
                    else
                    {
                        out.hasAlign = true;
                        out.alignValue = std::max(out.alignValue, n);
                    }
                }
            }
        }
        else if (a.name == "align")
        {
            if (!allowRepr)
            {
                diags_.error(DiagID::InvalidAttrTarget, a.range,
                             std::string("#[align(...)] is not allowed on ") + targetKind);
                continue;
            }
            if (a.args.size() != 1 || !a.args[0].isInt)
            {
                diags_.error(DiagID::InvalidAlignValue, a.range, "#[align(N)] expects a single integer argument");
                continue;
            }
            uint64_t n = static_cast<uint64_t>(a.args[0].intVal);
            if (!LayoutCalculator::isPowerOfTwo(n))
            {
                diags_.error(DiagID::InvalidAlignValue, a.range, "#[align(N)] value must be a power of two");
                continue;
            }
            out.hasAlign = true;
            out.alignValue = std::max(out.alignValue, n);
        }
        else if (a.name == "packed")
        {
            if (!allowRepr)
            {
                diags_.error(DiagID::InvalidAttrTarget, a.range,
                             std::string("#[packed] is not allowed on ") + targetKind);
                continue;
            }
            out.isPacked = true;
            out.packedAlign = 1;
            if (!a.args.empty())
            {
                if (a.args.size() != 1 || !a.args[0].isInt)
                {
                    diags_.error(DiagID::InvalidPackedValue, a.range, "#[packed(N)] expects a single integer argument");
                }
                else
                {
                    uint64_t n = static_cast<uint64_t>(a.args[0].intVal);
                    if (!LayoutCalculator::isPowerOfTwo(n))
                    {
                        diags_.error(DiagID::InvalidPackedValue, a.range, "#[packed(N)] value must be a power of two");
                    }
                    else
                    {
                        out.packedAlign = n;
                    }
                }
            }
        }
        else if (a.name == "local")
        {
            if (!allowLocal)
            {
                diags_.error(DiagID::InvalidAttrTarget, a.range,
                             std::string("#[local] is not allowed on ") + targetKind);
                continue;
            }
            out.isLocal = true;
        }
        else if (a.name == "thread_local")
        {
            if (!allowTLS)
            {
                diags_.error(DiagID::InvalidAttrTarget, a.range,
                             std::string("#[thread_local] is not allowed on ") + targetKind);
                continue;
            }
            out.isThreadLocal = true;
        }
        else if (a.name == "link")
        {
            if (!allowLink)
            {
                diags_.error(DiagID::InvalidAttrTarget, a.range,
                             std::string("#[link(...)] is not allowed on ") + targetKind);
                continue;
            }
            for (const auto &arg : a.args)
            {
                if (arg.isString && !arg.strVal.empty())
                {
                    out.linkLibs.push_back(arg.strVal);
                }
                else
                {
                    diags_.error(DiagID::InvalidAttribute, a.range, "#[link(\"lib\")] expects a library name string");
                }
            }
        }
        else if (a.name == "export_name" || a.name == "link_name")
        {
            if (!allowExport)
            {
                diags_.error(DiagID::InvalidAttrTarget, a.range,
                             std::string("#[export_name] is not allowed on ") + targetKind);
                continue;
            }
            if (a.hasEqValue && a.eqIsString && !a.eqStrVal.empty())
            {
                out.exportName = a.eqStrVal;
            }
            else
            {
                diags_.error(DiagID::InvalidExportName, a.range,
                             "#[export_name = \"symbol\"] expects a non-empty string");
            }
        }
        else if (a.name == "inline")
        {
            if (!allowInline)
            {
                diags_.error(DiagID::InvalidAttrTarget, a.range,
                             std::string("#[inline] is not allowed on ") + targetKind);
                continue;
            }
            out.isInline = true;
        }
        else if (a.name == "no_inline")
        {
            if (!allowInline)
            {
                diags_.error(DiagID::InvalidAttrTarget, a.range,
                             std::string("#[no_inline] is not allowed on ") + targetKind);
                continue;
            }
            out.isNoInline = true;
        }
        else
        {
            diags_.error(DiagID::InvalidAttribute, a.range, "unknown attribute '#[" + a.name + "]'");
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Pass 1: Collect top-level declarations
// ---------------------------------------------------------------------------

void Sema::collectTopLevelDecls(TranslationUnit *tu)
{
    auto &tc = ctx_.types();
    for (Decl *d : tu->decls)
    {
        switch (d->kind)
        {
        case DeclKind::Import:
            break;
        case DeclKind::Struct: {
            auto *sd = d->structDecl;
            sd->attrs = processAttrs(sd->rawAttrs, "struct", true, false, false, false, false, false);
            if (auto *existing = scopes_.lookupTypeLocal(sd->name))
            {
                if (existing->kind == TypeSymbolKind::Struct)
                {
                    StructDecl *prev = structs_[sd->name];
                    if (prev->isOpaque && !sd->isOpaque)
                    {
                        if (prev->genericParams.size() != sd->genericParams.size())
                        {
                            diags_.error(DiagID::InvalidGenericArity, sd->nameRange,
                                         "definition of '" + sd->name +
                                             "' has different generic parameter count than forward declaration");
                        }
                        prev->rawAttrs = sd->rawAttrs;
                        prev->attrs = sd->attrs;
                        prev->range = sd->range;
                        prev->nameRange = sd->nameRange;
                        prev->genericParams = sd->genericParams;
                        prev->fields = sd->fields;
                        prev->isOpaque = false;
                        break;
                    }
                    if (sd->isOpaque && prev->genericParams.size() == sd->genericParams.size())
                    {
                        break; // redundant forward declaration
                    }
                }
                diags_.error(DiagID::DuplicateDeclaration, sd->nameRange,
                             "duplicate type declaration '" + sd->name + "'");
            }
            else
            {
                scopes_.insertType(
                    {TypeSymbolKind::Struct, sd->name, sd, sd->isGeneric() ? nullptr : tc.getStructType(sd), 0});
                structs_[sd->name] = sd;
            }
            break;
        }
        case DeclKind::Union: {
            auto *ud = d->unionDecl;
            ud->attrs = processAttrs(ud->rawAttrs, "union", true, false, false, false, false, false);
            if (!ud->isOpaque && ud->fields.empty())
            {
                diags_.error(DiagID::EmptyUnion, ud->nameRange,
                             "union '" + ud->name + "' must have at least one field");
            }
            if (auto *existing = scopes_.lookupTypeLocal(ud->name))
            {
                if (existing->kind == TypeSymbolKind::Union)
                {
                    UnionDecl *prev = unions_[ud->name];
                    if (prev->isOpaque && !ud->isOpaque)
                    {
                        if (prev->genericParams.size() != ud->genericParams.size())
                        {
                            diags_.error(DiagID::InvalidGenericArity, ud->nameRange,
                                         "definition of '" + ud->name +
                                             "' has different generic parameter count than forward declaration");
                        }
                        prev->rawAttrs = ud->rawAttrs;
                        prev->attrs = ud->attrs;
                        prev->range = ud->range;
                        prev->nameRange = ud->nameRange;
                        prev->genericParams = ud->genericParams;
                        prev->fields = ud->fields;
                        prev->isOpaque = false;
                        break;
                    }
                    if (ud->isOpaque && prev->genericParams.size() == ud->genericParams.size())
                    {
                        break; // redundant forward declaration
                    }
                }
                diags_.error(DiagID::DuplicateDeclaration, ud->nameRange,
                             "duplicate type declaration '" + ud->name + "'");
            }
            else
            {
                scopes_.insertType(
                    {TypeSymbolKind::Union, ud->name, ud, ud->isGeneric() ? nullptr : tc.getUnionType(ud), 0});
                unions_[ud->name] = ud;
            }
            break;
        }
        case DeclKind::Enum: {
            auto *ed = d->enumDecl;
            ed->attrs = processAttrs(ed->rawAttrs, "enum", true, false, false, false, false, false);
            if (scopes_.lookupTypeLocal(ed->name))
            {
                diags_.error(DiagID::DuplicateDeclaration, ed->nameRange,
                             "duplicate type declaration '" + ed->name + "'");
            }
            else
            {
                scopes_.insertType({TypeSymbolKind::Enum, ed->name, ed, tc.getEnumType(ed), 0});
                enums_[ed->name] = ed;
            }
            break;
        }
        case DeclKind::TypeAlias: {
            auto *ta = d->typeAliasDecl;
            if (scopes_.lookupTypeLocal(ta->name))
            {
                diags_.error(DiagID::DuplicateDeclaration, ta->nameRange,
                             "duplicate type declaration '" + ta->name + "'");
            }
            else
            {
                scopes_.insertType({TypeSymbolKind::TypeAlias, ta->name, ta, nullptr, 0});
                typeAliases_[ta->name] = ta;
            }
            break;
        }
        case DeclKind::Const: {
            auto *cd = d->constDecl;
            if (scopes_.lookupValueLocal(cd->name))
            {
                diags_.error(DiagID::DuplicateDeclaration, cd->nameRange, "duplicate declaration '" + cd->name + "'");
            }
            else
            {
                scopes_.insertValue({BindingKind::Const, cd->name, nullptr, cd, 0, nullptr, d->isImported});
                allConsts_.push_back(cd);
            }
            break;
        }
        case DeclKind::Static: {
            auto *sd = d->staticDecl;
            sd->attrs = processAttrs(sd->rawAttrs, "static", false, false, true, true, true, false);
            sd->symbolName = sd->attrs.exportName ? *sd->attrs.exportName : sd->name;
            if (scopes_.lookupValueLocal(sd->name))
            {
                diags_.error(DiagID::DuplicateDeclaration, sd->nameRange, "duplicate declaration '" + sd->name + "'");
            }
            else
            {
                scopes_.insertValue({BindingKind::Static, sd->name, nullptr, sd, 0, nullptr, sd->isImported});
                allStatics_.push_back(sd);
            }
            break;
        }
        case DeclKind::Function: {
            auto *fn = d->fnDecl;
            fn->attrs = processAttrs(fn->rawAttrs, "fn", false, false, true, false, true, true);
            fn->symbolName = fn->attrs.exportName ? *fn->attrs.exportName : fn->name;
            if (scopes_.lookupValueLocal(fn->name))
            {
                diags_.error(DiagID::DuplicateDeclaration, fn->nameRange,
                             "duplicate function declaration '" + fn->name + "'");
            }
            else
            {
                scopes_.insertValue({BindingKind::Function, fn->name, nullptr, fn, 0, nullptr, fn->isImported});
                allFns_.push_back(fn);
                fnMap_[fn->name] = fn;
            }
            break;
        }
        case DeclKind::ExternBlock: {
            auto *eb = d->externBlock;
            eb->attrs = processAttrs(eb->rawAttrs, "extern block", false, true, false, false, false, false);
            for (const auto &lib : eb->attrs.linkLibs)
            {
                if (std::find(tu->linkLibs.begin(), tu->linkLibs.end(), lib) == tu->linkLibs.end())
                {
                    tu->linkLibs.push_back(lib);
                }
            }
            for (StaticDecl *sd : eb->statics)
            {
                sd->attrs = processAttrs(sd->rawAttrs, "extern static", false, false, false, true, true, false);
                sd->symbolName = sd->attrs.exportName ? *sd->attrs.exportName : sd->name;
                sd->isImported = d->isImported;
                if (!scopes_.lookupValueLocal(sd->name))
                {
                    scopes_.insertValue({BindingKind::Static, sd->name, nullptr, sd, 0, nullptr, sd->isImported});
                    allStatics_.push_back(sd);
                }
                else
                {
                    // Repeating an identical extern declaration is allowed, as in C.
                    auto *sym = scopes_.lookupValueLocal(sd->name);
                    StaticDecl *first = nullptr;
                    for (StaticDecl *other : allStatics_)
                    {
                        if (sym && sym->decl == other && other->isExtern)
                            first = other;
                    }
                    if (first)
                        externStaticRedecls_.push_back({first, sd});
                    else if (!d->isImported)
                        diags_.error(DiagID::DuplicateDeclaration, sd->nameRange,
                                     "duplicate declaration '" + sd->name + "'");
                }
            }
            for (FnDecl *fn : eb->functions)
            {
                fn->attrs = processAttrs(fn->rawAttrs, "extern fn", false, false, false, false, true, false);
                fn->symbolName = fn->attrs.exportName ? *fn->attrs.exportName : fn->name;
                fn->isImported = d->isImported;
                if (!scopes_.lookupValueLocal(fn->name))
                {
                    scopes_.insertValue({BindingKind::Function, fn->name, nullptr, fn, 0, nullptr, fn->isImported});
                    allExternFns_.push_back(fn);
                    fnMap_[fn->name] = fn;
                }
                else
                {
                    auto it = fnMap_.find(fn->name);
                    if (it != fnMap_.end() && it->second->isExtern)
                        externFnRedecls_.push_back({it->second, fn});
                    else if (!d->isImported)
                        diags_.error(DiagID::DuplicateDeclaration, fn->nameRange,
                                     "duplicate extern function '" + fn->name + "'");
                }
            }
            break;
        }
        case DeclKind::Impl:
            allImpls_.push_back(d->implBlock);
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// Type resolution
// ---------------------------------------------------------------------------

void Sema::resolveTypeAlias(TypeAliasDecl *ta)
{
    if (ta->resolvedType)
        return;
    if (resolvingAliases_.count(ta->name))
    {
        diags_.error(DiagID::TypeAliasCycle, ta->nameRange, "cyclic type alias '" + ta->name + "'");
        ta->resolvedType = ctx_.types().errorTy();
        return;
    }
    resolvingAliases_.insert(ta->name);
    ta->resolvedType = resolveTypeExpr(ta->targetType);
    resolvingAliases_.erase(ta->name);
    if (auto *sym = scopes_.lookupType(ta->name))
    {
        sym->resolvedType = ta->resolvedType;
    }
}

void Sema::checkNoVoidValue(TypePtr ty, SourceRange range, const char *what)
{
    if (ty && ty->isVoid())
    {
        diags_.error(DiagID::VoidValueDisallowed, range,
                     std::string("'void' cannot be used as ") + what +
                         "; use '*void' / 'const *void' for opaque pointers or '()' for unit");
    }
    else if (ty && ty->isOpaqueAggregate())
    {
        diags_.error(DiagID::VoidValueDisallowed, range,
                     "cannot use opaque type '" + ty->toString() + "' by value as " + what +
                         "; use a pointer ('*" + ty->toString() + "') instead");
    }
}

bool Sema::resolveGenericArgsForParams(const std::vector<GenericParam> &params, std::vector<GenericArg> &args,
                                       std::vector<GenericArgVal> &out, SourceRange useRange)
{
    if (args.size() != params.size())
    {
        diags_.error(DiagID::InvalidGenericArity, useRange,
                     "expected " + std::to_string(params.size()) + " generic argument(s), got " +
                         std::to_string(args.size()));
        return false;
    }
    out.clear();
    out.reserve(params.size());
    for (size_t i = 0; i < params.size(); ++i)
    {
        if (params[i].isConst)
        {
            TypePtr constTy = params[i].resolvedConstType ? params[i].resolvedConstType : ctx_.types().usizeTy();
            Expr *exprToEval = args[i].constExpr;
            if (!exprToEval && args[i].typeArg && args[i].typeArg->kind == TypeExprKind::Named &&
                args[i].typeArg->path.size() == 1)
            {
                // Parser saw identifier `N` (e.g. RingBuffer<T, N>) in type position; look up const / const generic!
                const std::string &cname = args[i].typeArg->path[0].name;
                if (auto it = activeConstSubs_.find(cname); it != activeConstSubs_.end())
                {
                    out.push_back(GenericArgVal::fromConst(it->second.bits, it->second.type));
                    args[i].hasResolvedConst = true;
                    args[i].resolvedConstVal = it->second.bits;
                    args[i].resolvedConstType = it->second.type;
                    continue;
                }
                if (auto *vs = scopes_.lookupValue(cname))
                {
                    if (vs->kind == BindingKind::ConstGeneric)
                    {
                        out.push_back(GenericArgVal::fromConst(vs->constGenericVal, vs->type));
                        args[i].hasResolvedConst = true;
                        args[i].resolvedConstVal = vs->constGenericVal;
                        args[i].resolvedConstType = vs->type;
                        continue;
                    }
                    if (vs->kind == BindingKind::Const)
                    {
                        auto *cd = static_cast<const ConstDecl *>(vs->decl);
                        if (cd->evaluated)
                        {
                            out.push_back(GenericArgVal::fromConst(cd->resolvedIntVal, cd->resolvedType));
                            args[i].hasResolvedConst = true;
                            args[i].resolvedConstVal = cd->resolvedIntVal;
                            args[i].resolvedConstType = cd->resolvedType;
                            continue;
                        }
                    }
                }
                diags_.error(DiagID::InvalidGenericArg, args[i].range,
                             "expected constant value for const generic parameter '" + params[i].name + "'");
                return false;
            }
            if (!exprToEval)
            {
                diags_.error(DiagID::InvalidGenericArg, args[i].range,
                             "expected constant expression for const generic parameter '" + params[i].name + "'");
                return false;
            }
            ConstEvaluator ev(ctx_.types(), layout_, diags_, scopes_,
                              [this](TypeExpr *te) { return resolveTypeExpr(te); });
            auto val = ev.eval(exprToEval, constTy);
            if (!val)
                return false;
            args[i].hasResolvedConst = true;
            args[i].resolvedConstVal = val->intBits;
            args[i].resolvedConstType = constTy;
            out.push_back(GenericArgVal::fromConst(val->intBits, constTy));
        }
        else
        {
            if (args[i].isConst || !args[i].typeArg)
            {
                diags_.error(DiagID::InvalidGenericArg, args[i].range,
                             "expected type argument for generic parameter '" + params[i].name + "'");
                return false;
            }
            TypePtr ty = resolveTypeExpr(args[i].typeArg);
            args[i].resolvedType = ty;
            out.push_back(GenericArgVal::fromType(ty));
        }
    }
    return true;
}

TypePtr Sema::resolveStructOrUnionType(const std::string &name, std::vector<GenericArg> &gargs, SourceRange range)
{
    auto &tc = ctx_.types();
    if (auto it = structs_.find(name); it != structs_.end())
    {
        StructDecl *sd = it->second;
        if (sd->isGeneric())
        {
            std::vector<GenericArgVal> resolvedArgs;
            if (!resolveGenericArgsForParams(sd->genericParams, gargs, resolvedArgs, range))
            {
                return tc.errorTy();
            }
            TypePtr st = tc.getStructType(sd, resolvedArgs);
            if (!st->containsGenericOrUnresolved() && !st->containsTypeVar())
            {
                mono_.recordAggregate(st);
            }
            return st;
        }
        if (!gargs.empty())
        {
            diags_.error(DiagID::InvalidGenericArity, range, "struct '" + name + "' does not accept generic arguments");
        }
        return tc.getStructType(sd);
    }
    if (auto it = unions_.find(name); it != unions_.end())
    {
        UnionDecl *ud = it->second;
        if (ud->isGeneric())
        {
            std::vector<GenericArgVal> resolvedArgs;
            if (!resolveGenericArgsForParams(ud->genericParams, gargs, resolvedArgs, range))
            {
                return tc.errorTy();
            }
            TypePtr ut = tc.getUnionType(ud, resolvedArgs);
            if (!ut->containsGenericOrUnresolved() && !ut->containsTypeVar())
            {
                mono_.recordAggregate(ut);
            }
            return ut;
        }
        if (!gargs.empty())
        {
            diags_.error(DiagID::InvalidGenericArity, range, "union '" + name + "' does not accept generic arguments");
        }
        return tc.getUnionType(ud);
    }
    return nullptr;
}

TypePtr Sema::resolveTypeExpr(TypeExpr *te)
{
    if (!te)
        return ctx_.types().unitTy();
    auto &tc = ctx_.types();

    switch (te->kind)
    {
    case TypeExprKind::Unit:
        te->resolvedType = tc.unitTy();
        return te->resolvedType;
    case TypeExprKind::Ptr: {
        TypePtr pointee = resolveTypeExpr(te->pointee);
        te->resolvedType = tc.getPtrType(pointee, false);
        return te->resolvedType;
    }
    case TypeExprKind::ConstPtr: {
        TypePtr pointee = resolveTypeExpr(te->pointee);
        te->resolvedType = tc.getPtrType(pointee, true);
        return te->resolvedType;
    }
    case TypeExprKind::Array: {
        TypePtr elem = resolveTypeExpr(te->elemType);
        checkNoVoidValue(elem, te->elemType->range, "an array element type");
        if (te->arrayLen && te->arrayLen->kind == ExprKind::Path && te->arrayLen->path.size() == 1)
        {
            const std::string &lenName = te->arrayLen->path[0].name;
            if (auto it = activeConstSubs_.find(lenName); it != activeConstSubs_.end())
            {
                uint64_t n = static_cast<uint64_t>(it->second.bits);
                if (n == 0)
                {
                    diags_.error(DiagID::ArrayLengthNegativeOrZero, te->arrayLen->range,
                                 "array length must be greater than zero");
                }
                te->resolvedType = tc.getArrayType(elem, n);
                return te->resolvedType;
            }
            if (auto *vs = scopes_.lookupValue(lenName))
            {
                if (vs->kind == BindingKind::ConstGeneric)
                {
                    te->resolvedType = tc.getSymbolicArrayType(elem, lenName);
                    return te->resolvedType;
                }
            }
        }
        ConstEvaluator ev(tc, layout_, diags_, scopes_, [this](TypeExpr *sub) { return resolveTypeExpr(sub); });
        auto val = ev.eval(te->arrayLen, tc.usizeTy());
        if (!val)
        {
            te->resolvedType = tc.errorTy();
            return te->resolvedType;
        }
        if (val->kind != ConstValue::Kind::Int || val->asSigned() <= 0)
        {
            diags_.error(DiagID::ArrayLengthNegativeOrZero, te->arrayLen->range,
                         "array length must be a positive constant integer");
            te->resolvedType = tc.errorTy();
            return te->resolvedType;
        }
        te->resolvedType = tc.getArrayType(elem, static_cast<uint64_t>(val->intBits));
        return te->resolvedType;
    }
    case TypeExprKind::FnPtr: {
        std::vector<TypePtr> ps;
        for (TypeExpr *p : te->paramTypes)
        {
            TypePtr pt = resolveTypeExpr(p);
            checkNoVoidValue(pt, p->range, "a function parameter type");
            if (te->abi == AbiKind::C)
                checkNotArrayInCAbi(pt, p->range);
            ps.push_back(pt);
        }
        TypePtr ret = te->retType ? resolveTypeExpr(te->retType) : tc.unitTy();
        if (te->retType && te->abi == AbiKind::C)
            checkNotArrayInCAbi(ret, te->retType->range);
        te->resolvedType = tc.getFnPtrType(std::move(ps), ret, te->isVariadic, te->abi);
        return te->resolvedType;
    }
    case TypeExprKind::Named: {
        if (te->path.empty())
            return tc.errorTy();
        const std::string &name = te->path[0].name;
        if (name == "Self")
        {
            if (auto *ts = scopes_.lookupType("Self"))
            {
                te->resolvedType = ts->resolvedType;
                return te->resolvedType;
            }
            diags_.error(DiagID::UndefinedType, te->range, "'Self' is only valid inside an impl block");
            return tc.errorTy();
        }
        if (auto it = activeTypeSubs_.find(name); it != activeTypeSubs_.end())
        {
            te->resolvedType = it->second;
            return te->resolvedType;
        }
        if (TypePtr prim = tc.lookupPrimitive(name))
        {
            te->resolvedType = prim;
            return prim;
        }
        if (auto *ts = scopes_.lookupType(name))
        {
            if (ts->kind == TypeSymbolKind::GenericParam)
            {
                te->resolvedType = ts->resolvedType;
                return te->resolvedType;
            }
            if (ts->kind == TypeSymbolKind::TypeAlias)
            {
                auto *ta = static_cast<TypeAliasDecl *>(const_cast<void *>(ts->decl));
                resolveTypeAlias(ta);
                te->resolvedType = ta->resolvedType;
                return te->resolvedType;
            }
            if (ts->kind == TypeSymbolKind::Enum)
            {
                te->resolvedType = tc.getEnumType(static_cast<const EnumDecl *>(ts->decl));
                return te->resolvedType;
            }
            if (ts->kind == TypeSymbolKind::Struct || ts->kind == TypeSymbolKind::Union)
            {
                TypePtr resolved = resolveStructOrUnionType(name, te->path[0].genericArgs, te->range);
                te->resolvedType = resolved ? resolved : tc.errorTy();
                return te->resolvedType;
            }
        }
        diags_.error(DiagID::UndefinedType, te->range, "unknown type '" + name + "'");
        te->resolvedType = tc.errorTy();
        return te->resolvedType;
    }
    }
    return tc.errorTy();
}

TypePtr Sema::substituteType(TypePtr ty, const std::vector<GenericParam> &params,
                             const std::vector<GenericArgVal> &args)
{
    if (!ty || params.empty() || args.empty())
        return ty;
    auto &tc = ctx_.types();
    switch (ty->kind)
    {
    case TypeKind::GenericParam:
        if (ty->genericParamIndex < args.size() && args[ty->genericParamIndex].isType)
        {
            return args[ty->genericParamIndex].typeArg;
        }
        return ty;
    case TypeKind::Ptr:
        return tc.getPtrType(substituteType(ty->pointee, params, args), ty->isConstPtr);
    case TypeKind::Array: {
        TypePtr elem = substituteType(ty->elemType, params, args);
        if (!ty->symbolicArrayLen.empty())
        {
            for (size_t i = 0; i < params.size() && i < args.size(); ++i)
            {
                if (params[i].isConst && params[i].name == ty->symbolicArrayLen && !args[i].isType)
                {
                    return tc.getArrayType(elem, static_cast<uint64_t>(args[i].constArg.bits));
                }
            }
            return ty;
        }
        return tc.getArrayType(elem, ty->arrayLen);
    }
    case TypeKind::FnPtr: {
        std::vector<TypePtr> ps;
        for (TypePtr p : ty->paramTypes)
            ps.push_back(substituteType(p, params, args));
        return tc.getFnPtrType(std::move(ps), substituteType(ty->returnType, params, args), ty->isVariadic, ty->abi);
    }
    case TypeKind::Struct: {
        if (ty->genericArgs.empty())
            return ty;
        std::vector<GenericArgVal> sub;
        for (const auto &ga : ty->genericArgs)
        {
            if (ga.isType)
                sub.push_back(GenericArgVal::fromType(substituteType(ga.typeArg, params, args)));
            else
                sub.push_back(ga);
        }
        TypePtr st = tc.getStructType(ty->structDecl, std::move(sub));
        if (!st->containsGenericOrUnresolved() && !st->containsTypeVar())
            mono_.recordAggregate(st);
        return st;
    }
    case TypeKind::Union: {
        if (ty->genericArgs.empty())
            return ty;
        std::vector<GenericArgVal> sub;
        for (const auto &ga : ty->genericArgs)
        {
            if (ga.isType)
                sub.push_back(GenericArgVal::fromType(substituteType(ga.typeArg, params, args)));
            else
                sub.push_back(ga);
        }
        TypePtr ut = tc.getUnionType(ty->unionDecl, std::move(sub));
        if (!ut->containsGenericOrUnresolved() && !ut->containsTypeVar())
            mono_.recordAggregate(ut);
        return ut;
    }
    default:
        return ty;
    }
}

// ---------------------------------------------------------------------------
// Pass 2 & 3: Headers, Layouts, Consts
// ---------------------------------------------------------------------------

void Sema::resolveRecordFields(std::vector<FieldDecl> &fields, const std::string &ownerName, bool isStruct,
                               const std::vector<GenericParam> &genericParams,
                               std::unordered_set<std::string> &seenNames)
{
    auto &tc = ctx_.types();
    auto makeIdentityArgs = [&]() {
        std::vector<GenericArgVal> idArgs;
        idArgs.reserve(genericParams.size());
        for (uint32_t i = 0; i < genericParams.size(); ++i)
        {
            if (genericParams[i].isConst)
            {
                idArgs.push_back(GenericArgVal::fromConst(0, genericParams[i].resolvedConstType));
            }
            else
            {
                idArgs.push_back(GenericArgVal::fromType(tc.getGenericParamType(genericParams[i].name, i)));
            }
        }
        return idArgs;
    };

    for (auto &f : fields)
    {
        f.parsedAttrs = processAttrs(f.attrs, f.isAnonymous ? "anonymous record" : "field", true, false, false, false,
                                     false, false);
        if (f.isAnonymous && f.anonStruct)
        {
            StructDecl *as = f.anonStruct;
            as->attrs = f.parsedAttrs;
            as->genericParams = genericParams;
            resolveRecordFields(as->fields, ownerName, true, genericParams, seenNames);
            as->resolvedType = genericParams.empty() ? tc.getStructType(as) : tc.getStructType(as, makeIdentityArgs());
            f.resolvedType = as->resolvedType;
        }
        else if (f.isAnonymous && f.anonUnion)
        {
            UnionDecl *au = f.anonUnion;
            au->attrs = f.parsedAttrs;
            if (au->fields.empty())
            {
                diags_.error(DiagID::EmptyUnion, au->range, "anonymous union must have at least one field");
            }
            au->genericParams = genericParams;
            resolveRecordFields(au->fields, ownerName, false, genericParams, seenNames);
            au->resolvedType = genericParams.empty() ? tc.getUnionType(au) : tc.getUnionType(au, makeIdentityArgs());
            f.resolvedType = au->resolvedType;
        }
        else
        {
            if (!seenNames.insert(f.name).second)
            {
                diags_.error(DiagID::DuplicateField, f.range,
                             std::string("duplicate field '") + f.name + "' in " + (isStruct ? "struct" : "union") +
                                 " '" + ownerName + "'");
            }
            f.resolvedType = resolveTypeExpr(f.type);
            checkNoVoidValue(f.resolvedType, f.type->range, isStruct ? "a struct field type" : "a union field type");
        }
    }
}

void Sema::resolveAggregateHeaders(TranslationUnit *tu)
{
    auto &tc = ctx_.types();
    for (Decl *d : tu->decls)
    {
        if (d->kind == DeclKind::TypeAlias)
        {
            resolveTypeAlias(d->typeAliasDecl);
        }
        else if (d->kind == DeclKind::Enum)
        {
            resolveEnumDecl(d->enumDecl);
        }
    }
    for (Decl *d : tu->decls)
    {
        if (d->kind == DeclKind::Struct)
        {
            auto *sd = d->structDecl;
            auto sit = structs_.find(sd->name);
            if (sit == structs_.end() || sit->second != sd)
                continue;
            scopes_.push();
            for (uint32_t i = 0; i < sd->genericParams.size(); ++i)
            {
                auto &gp = sd->genericParams[i];
                if (gp.isConst)
                {
                    gp.resolvedConstType = resolveTypeExpr(gp.constType);
                    if (!gp.resolvedConstType->isInt() && !gp.resolvedConstType->isBool())
                    {
                        diags_.error(DiagID::InvalidGenericArg, gp.range,
                                     "const generic parameter must have integer or bool type");
                    }
                    scopes_.insertValue({BindingKind::ConstGeneric, gp.name, gp.resolvedConstType, nullptr, 0});
                }
                else
                {
                    TypePtr gpt = tc.getGenericParamType(gp.name, i);
                    scopes_.insertType({TypeSymbolKind::GenericParam, gp.name, nullptr, gpt, i});
                }
            }
            if (!sd->isOpaque)
            {
                std::unordered_set<std::string> fieldNames;
                resolveRecordFields(sd->fields, sd->name, true, sd->genericParams, fieldNames);
            }
            if (!sd->isGeneric())
                sd->resolvedType = tc.getStructType(sd);
            scopes_.pop();
        }
        else if (d->kind == DeclKind::Union)
        {
            auto *ud = d->unionDecl;
            auto uit = unions_.find(ud->name);
            if (uit == unions_.end() || uit->second != ud)
                continue;
            scopes_.push();
            for (uint32_t i = 0; i < ud->genericParams.size(); ++i)
            {
                auto &gp = ud->genericParams[i];
                if (gp.isConst)
                {
                    gp.resolvedConstType = resolveTypeExpr(gp.constType);
                    scopes_.insertValue({BindingKind::ConstGeneric, gp.name, gp.resolvedConstType, nullptr, 0});
                }
                else
                {
                    TypePtr gpt = tc.getGenericParamType(gp.name, i);
                    scopes_.insertType({TypeSymbolKind::GenericParam, gp.name, nullptr, gpt, i});
                }
            }
            if (!ud->isOpaque)
            {
                std::unordered_set<std::string> fieldNames;
                resolveRecordFields(ud->fields, ud->name, false, ud->genericParams, fieldNames);
            }
            if (!ud->isGeneric())
                ud->resolvedType = tc.getUnionType(ud);
            scopes_.pop();
        }
    }
}

void Sema::resolveEnumDecl(EnumDecl *ed)
{
    auto &tc = ctx_.types();
    if (!ed->resolvedUnderlyingType)
    {
        ed->resolvedUnderlyingType = resolveTypeExpr(ed->underlyingType);
        if (!ed->resolvedUnderlyingType->isInt())
        {
            diags_.error(DiagID::TypeMismatch, ed->underlyingType->range,
                         "enum underlying type must be an integer type (e.g. i32, u32), got '" +
                             ed->resolvedUnderlyingType->toString() + "'");
            ed->resolvedUnderlyingType = tc.i32Ty();
        }
        ed->resolvedType = tc.getEnumType(ed);
    }
}

void Sema::resolveStaticAndConstHeaders(TranslationUnit *tu)
{
    (void)tu;
    for (ConstDecl *cd : allConsts_)
    {
        cd->resolvedType = resolveTypeExpr(cd->type);
        checkNoVoidValue(cd->resolvedType, cd->type->range, "a const type");
        if (auto *sym = scopes_.lookupValue(cd->name))
            sym->type = cd->resolvedType;
    }
    for (StaticDecl *sd : allStatics_)
    {
        sd->resolvedType = resolveTypeExpr(sd->type);
        checkNoVoidValue(sd->resolvedType, sd->type->range, "a static variable type");
        if (auto *sym = scopes_.lookupValue(sd->name))
            sym->type = sd->resolvedType;
    }
}

namespace
{

// Same type as far as the C ABI and symbol are concerned; pointer const-ness is ignored.
bool sameCType(TypePtr a, TypePtr b)
{
    if (a == b)
        return true;
    if (!a || !b || a->kind != b->kind)
        return false;
    if (a->isPtr())
        return sameCType(a->pointee, b->pointee);
    if (a->isFnPtr())
    {
        if (a->abi != b->abi || a->isVariadic != b->isVariadic || a->paramTypes.size() != b->paramTypes.size())
            return false;
        for (size_t i = 0; i < a->paramTypes.size(); ++i)
        {
            if (!sameCType(a->paramTypes[i], b->paramTypes[i]))
                return false;
        }
        return sameCType(a->returnType, b->returnType);
    }
    if (a->isArray())
        return a->arrayLen == b->arrayLen && sameCType(a->elemType, b->elemType);
    return false;
}

} // namespace

void Sema::checkRedeclarations()
{
    for (auto &[first, later] : externFnRedecls_)
    {
        if (first->symbolName != later->symbolName || !sameCType(first->resolvedFnType, later->resolvedFnType))
        {
            diags_.error(DiagID::ConflictingDeclaration, later->nameRange,
                         "conflicting declarations of extern function '" + later->name + "': '" +
                             first->resolvedFnType->toString() + "' and '" + later->resolvedFnType->toString() + "'");
        }
    }
    for (auto &[first, later] : externStaticRedecls_)
    {
        later->resolvedType = resolveTypeExpr(later->type);
        if (first->symbolName != later->symbolName || !sameCType(first->resolvedType, later->resolvedType))
        {
            diags_.error(DiagID::ConflictingDeclaration, later->nameRange,
                         "conflicting declarations of extern static '" + later->name + "'");
        }
    }
}

void Sema::checkNotArrayInCAbi(TypePtr ty, SourceRange range)
{
    if (ty && ty->isArray())
    {
        diags_.error(DiagID::ArrayByValueInCAbi, range,
                     "C has no by-value arrays in parameters or returns; use a pointer instead of '" +
                         ty->toString() + "'");
    }
}

void Sema::resolveFnAndImplHeaders(TranslationUnit *tu)
{
    (void)tu;
    auto &tc = ctx_.types();

    auto resolveFnSig = [&](FnDecl *fn) {
        scopes_.push();
        for (uint32_t i = 0; i < fn->genericParams.size(); ++i)
        {
            auto &gp = fn->genericParams[i];
            if (gp.isConst)
            {
                gp.resolvedConstType = resolveTypeExpr(gp.constType);
                scopes_.insertValue({BindingKind::ConstGeneric, gp.name, gp.resolvedConstType, nullptr, 0});
            }
            else
            {
                TypePtr gpt = tc.getGenericParamType(gp.name, i);
                scopes_.insertType({TypeSymbolKind::GenericParam, gp.name, nullptr, gpt, i});
            }
        }
        std::vector<TypePtr> ptypes;
        std::unordered_set<std::string> seenParams;
        for (auto &p : fn->params)
        {
            if (p.name != "_" && !p.name.empty() && !seenParams.insert(p.name).second)
            {
                diags_.error(DiagID::DuplicateParameter, p.type->range, "duplicate parameter '" + p.name + "'");
            }
            p.resolvedType = resolveTypeExpr(p.type);
            checkNoVoidValue(p.resolvedType, p.type->range, "a parameter type");
            if (fn->abi == AbiKind::C || fn->isExtern)
                checkNotArrayInCAbi(p.resolvedType, p.type->range);
            ptypes.push_back(p.resolvedType);
        }
        fn->resolvedRetType = fn->retType ? resolveTypeExpr(fn->retType) : tc.unitTy();
        if (fn->retType && (fn->abi == AbiKind::C || fn->isExtern))
            checkNotArrayInCAbi(fn->resolvedRetType, fn->retType->range);
        if (fn->resolvedRetType && fn->resolvedRetType->isOpaqueAggregate())
        {
            diags_.error(DiagID::VoidValueDisallowed, fn->retType->range,
                         "cannot return opaque type '" + fn->resolvedRetType->toString() +
                             "' by value; return a pointer instead");
        }
        fn->resolvedFnType = tc.getFnPtrType(std::move(ptypes), fn->resolvedRetType, fn->isVariadic, fn->abi);
        scopes_.pop();
        if (auto *sym = scopes_.lookupValue(fn->name))
        {
            sym->type = fn->resolvedFnType;
        }
    };

    for (auto &[first, later] : externFnRedecls_)
        resolveFnSig(later);
    for (FnDecl *fn : allExternFns_)
        resolveFnSig(fn);
    for (FnDecl *fn : allFns_)
        resolveFnSig(fn);

    for (ImplBlock *impl : allImpls_)
    {
        // Verify impl targets a struct ONLY (explicit Krust rule)
        if (!impl->targetType || impl->targetType->kind != TypeExprKind::Named || impl->targetType->path.empty())
        {
            diags_.error(DiagID::ImplOnNonStruct, impl->targetType ? impl->targetType->range : impl->range,
                         "impl blocks are only allowed on structs");
            continue;
        }
        const std::string &tname = impl->targetType->path[0].name;
        auto it = structs_.find(tname);
        if (it == structs_.end())
        {
            if (unions_.count(tname))
            {
                diags_.error(DiagID::ImplOnNonStruct, impl->targetType->range,
                             "impl blocks are not allowed on union '" + tname + "' (structs only)");
            }
            else if (enums_.count(tname))
            {
                diags_.error(DiagID::ImplOnNonStruct, impl->targetType->range,
                             "impl blocks are not allowed on enum '" + tname + "' (structs only)");
            }
            else if (tc.lookupPrimitive(tname))
            {
                diags_.error(DiagID::ImplOnNonStruct, impl->targetType->range,
                             "impl blocks are not allowed on primitive type '" + tname + "' (structs only)");
            }
            else
            {
                diags_.error(DiagID::UndefinedType, impl->targetType->range,
                             "unknown struct '" + tname + "' in impl block");
            }
            continue;
        }
        StructDecl *sd = it->second;
        impl->resolvedStruct = sd;

        scopes_.push();
        for (uint32_t i = 0; i < impl->genericParams.size(); ++i)
        {
            auto &gp = impl->genericParams[i];
            if (gp.isConst)
            {
                gp.resolvedConstType = resolveTypeExpr(gp.constType);
                scopes_.insertValue({BindingKind::ConstGeneric, gp.name, gp.resolvedConstType, nullptr, 0});
            }
            else
            {
                TypePtr gpt = tc.getGenericParamType(gp.name, i);
                scopes_.insertType({TypeSymbolKind::GenericParam, gp.name, nullptr, gpt, i});
            }
        }
        TypePtr selfTy = resolveTypeExpr(impl->targetType);
        impl->resolvedSelfType = selfTy;
        scopes_.insertType({TypeSymbolKind::SelfType, "Self", sd, selfTy, 0});

        for (MethodDecl *m : impl->methods)
        {
            m->attrs = processAttrs(m->rawAttrs, "method", false, false, false, false, true, true);
            m->ownerStruct = sd;
            m->ownerSelfType = selfTy;
            if (findMethod(sd, m->name) != nullptr)
            {
                diags_.error(DiagID::DuplicateMethod, m->nameRange,
                             "duplicate method '" + m->name + "' on struct '" + sd->name + "'");
            }
            scopes_.push();
            uint32_t baseIdx = static_cast<uint32_t>(impl->genericParams.size());
            for (uint32_t j = 0; j < m->genericParams.size(); ++j)
            {
                auto &gp = m->genericParams[j];
                if (gp.isConst)
                {
                    gp.resolvedConstType = resolveTypeExpr(gp.constType);
                    scopes_.insertValue({BindingKind::ConstGeneric, gp.name, gp.resolvedConstType, nullptr, 0});
                }
                else
                {
                    TypePtr gpt = tc.getGenericParamType(gp.name, baseIdx + j);
                    scopes_.insertType({TypeSymbolKind::GenericParam, gp.name, nullptr, gpt, baseIdx + j});
                }
            }
            std::vector<TypePtr> ptypes;
            if (m->receiver == ReceiverKind::SelfValue)
            {
                if (selfTy->isOpaqueAggregate())
                {
                    diags_.error(DiagID::VoidValueDisallowed, m->receiverRange,
                                 "cannot take opaque type '" + selfTy->toString() + "' by value 'self'; use '*self'");
                }
                ptypes.push_back(selfTy);
            }
            else if (m->receiver == ReceiverKind::SelfPtr)
                ptypes.push_back(tc.getPtrType(selfTy, false));
            std::unordered_set<std::string> seenParams;
            for (auto &p : m->params)
            {
                if (p.name != "_" && !p.name.empty() && !seenParams.insert(p.name).second)
                {
                    diags_.error(DiagID::DuplicateParameter, p.type->range,
                                 "duplicate parameter '" + p.name + "'");
                }
                p.resolvedType = resolveTypeExpr(p.type);
                checkNoVoidValue(p.resolvedType, p.type->range, "a parameter type");
                ptypes.push_back(p.resolvedType);
            }
            m->resolvedRetType = m->retType ? resolveTypeExpr(m->retType) : tc.unitTy();
            if (m->resolvedRetType && m->resolvedRetType->isOpaqueAggregate())
            {
                diags_.error(DiagID::VoidValueDisallowed, m->retType->range,
                             "cannot return opaque type '" + m->resolvedRetType->toString() +
                                 "' by value; return a pointer instead");
            }
            m->resolvedFnType = tc.getFnPtrType(std::move(ptypes), m->resolvedRetType, m->isVariadic, AbiKind::Krust);
            m->symbolName = m->attrs.exportName ? *m->attrs.exportName : ("_K_" + sd->name + "_" + m->name);
            scopes_.pop();
            implMethods_[sd].push_back({impl, m});
        }
        scopes_.pop();
    }
}

bool Sema::checkConstFits(const ConstDecl *cd, const ConstValue &val)
{
    TypePtr ty = cd->resolvedType;
    if (!ty || !ty->isInt() || val.kind != ConstValue::Kind::Int || ty->bitWidth >= 128)
        return true;
    KrustI128 one = 1;
    KrustI128 v = val.asSigned();
    KrustI128 low = ty->isSigned ? -(one << (ty->bitWidth - 1)) : 0;
    KrustI128 high = ty->isSigned ? (one << (ty->bitWidth - 1)) - 1 : (one << ty->bitWidth) - 1;
    if (v >= low && v <= high)
        return true;
    diags_.error(DiagID::InvalidConstExpr, cd->valueExpr->range,
                 "value of constant '" + cd->name + "' is out of range for '" + ty->toString() + "'");
    return false;
}

bool Sema::evalConstDecl(ConstDecl *cd, ConstEvaluator &ev)
{
    if (!cd)
        return false;
    if (cd->evaluated)
        return true;
    if (evaluatingConsts_.count(cd))
    {
        diags_.error(DiagID::InvalidConstExpr, cd->range, "cyclic constant definition involving '" + cd->name + "'");
        return false;
    }
    evaluatingConsts_.insert(cd);
    auto val = ev.eval(cd->valueExpr, cd->resolvedType);
    evaluatingConsts_.erase(cd);
    if (!val || !checkConstFits(cd, *val))
        return false;
    cd->evaluated = true;
    cd->resolvedIntVal = val->intBits;
    cd->resolvedFloatVal = val->floatVal;
    cd->resolvedBoolVal = val->boolVal;
    return true;
}

bool Sema::evalEnumDecl(EnumDecl *ed, ConstEvaluator &ev)
{
    if (!ed)
        return false;
    if (ed->evaluated)
        return true;
    if (evaluatingEnums_.count(ed))
    {
        diags_.error(DiagID::InvalidConstExpr, ed->range, "cyclic enum definition involving '" + ed->name + "'");
        return false;
    }
    evaluatingEnums_.insert(ed);
    std::unordered_set<std::string> seenNames;
    KrustI128 nextVal = 0;
    for (auto &v : ed->variants)
    {
        if (!seenNames.insert(v.name).second)
        {
            diags_.error(DiagID::DuplicateVariant, v.range,
                         "duplicate enum variant '" + v.name + "' in '" + ed->name + "'");
        }
        if (v.valueExpr)
        {
            auto cv = ev.eval(v.valueExpr, ed->resolvedUnderlyingType);
            if (cv)
            {
                bool wasNeg = (v.valueExpr->kind == ExprKind::Unary && v.valueExpr->op == TokenKind::Minus);
                // A negated value never fits an unsigned discriminant type.
                bool negatedUnsigned = wasNeg && !ed->resolvedUnderlyingType->isSigned && cv->intBits != 0;
                if (negatedUnsigned ||
                    !ev.fitsInIntType(cv->asSigned(), ed->resolvedUnderlyingType, wasNeg, cv->intBits))
                {
                    diags_.error(DiagID::EnumValueOverflow, v.range,
                                 "enum variant '" + v.name + "' value does not fit in '" +
                                     ed->resolvedUnderlyingType->toString() + "'");
                }
                nextVal = cv->asSigned();
            }
        }
        else
        {
            if (!ev.fitsInIntType(nextVal, ed->resolvedUnderlyingType, nextVal < 0, static_cast<KrustU128>(nextVal)))
            {
                diags_.error(DiagID::EnumValueOverflow, v.range,
                             "auto-incremented value of enum variant '" + v.name + "' overflows '" +
                                 ed->resolvedUnderlyingType->toString() + "'");
            }
        }
        v.resolvedValue = nextVal;
        nextVal += 1;
    }
    evaluatingEnums_.erase(ed);
    ed->evaluated = true;
    return true;
}

void Sema::computeLayoutsAndConsts(TranslationUnit *tu)
{
    (void)tu;
    auto &tc = ctx_.types();
    for (auto &[name, sd] : structs_)
    {
        if (sd->isGeneric() || sd->isOpaque)
            continue;
        auto lay = layout_.computeRecordLayout(sd->resolvedType, sd->range);
        if (lay)
        {
            sd->layout = *lay;
            sd->layoutComputed = true;
        }
    }
    for (auto &[name, ud] : unions_)
    {
        if (ud->isGeneric() || ud->isOpaque)
            continue;
        auto lay = layout_.computeRecordLayout(ud->resolvedType, ud->range);
        if (lay)
        {
            ud->layout = *lay;
            ud->layoutComputed = true;
        }
    }

    ConstEvaluator ev(
        tc, layout_, diags_, scopes_, [this](TypeExpr *te) { return resolveTypeExpr(te); },
        [this, &ev](const ConstDecl *cd) { return evalConstDecl(const_cast<ConstDecl *>(cd), ev); },
        [this, &ev](const EnumDecl *ed) { return evalEnumDecl(const_cast<EnumDecl *>(ed), ev); });
    for (ConstDecl *cd : allConsts_)
    {
        evalConstDecl(cd, ev);
    }
    // Evaluate enum variant discriminants (lazy callbacks also support const <-> enum in any order)
    for (auto &[name, ed] : enums_)
    {
        evalEnumDecl(ed, ev);
    }
    // Type-check static initializers and evaluate their scalar leaves for CodeGen
    for (StaticDecl *sd : allStatics_)
    {
        if (sd->isExtern || sd->isImported || !sd->initExpr)
            continue;
        checkStaticInit(sd, ev);
    }
}

void Sema::checkStaticInit(StaticDecl *sd, ConstEvaluator &ev)
{
    TypePtr declared = sd->resolvedType;
    if (!declared || declared->isError())
        return;

    const Expr *leaf = sd->initExpr;
    while (leaf->kind == ExprKind::Paren)
        leaf = leaf->lhs;
    if (leaf->kind == ExprKind::Unary && leaf->op == TokenKind::Minus)
        leaf = leaf->lhs;
    // A bare integer literal may initialise a float or pointer static ('static x: f64 = 0;').
    bool numericShorthand =
        leaf->kind == ExprKind::IntLit && (declared->isFloat() || declared->isPtr() || declared->isFnPtr());

    if (!numericShorthand)
    {
        scopes_.push();
        FnContext fc;
        fc.returnType = ctx_.types().unitTy();
        fc.unifier = std::make_unique<TypeUnifier>(ctx_.types());
        fnStack_.push_back(std::move(fc));
        uint64_t errorsBefore = diags_.errorCount();
        TypePtr actual = checkExpr(sd->initExpr, declared);
        if (!actual->isError() && !curFn()->unifier->unifyAssignable(actual, declared))
        {
            diags_.error(DiagID::TypeMismatch, sd->initExpr->range,
                         "expected '" + declared->toString() + "', found '" +
                             curFn()->unifier->resolveFinal(actual)->toString() + "'");
        }
        finalizeCurrentFn();
        fnStack_.pop_back();
        scopes_.pop();
        if (diags_.errorCount() != errorsBefore)
            return;
    }
    foldStaticInit(sd->initExpr, declared, ev);
}

void Sema::foldStaticInit(Expr *e, TypePtr ty, ConstEvaluator &ev)
{
    if (!e || !ty)
        return;
    switch (e->kind)
    {
    case ExprKind::Paren:
        foldStaticInit(e->lhs, ty, ev);
        return;
    case ExprKind::Null:
    case ExprKind::CStringLit:
        return;
    case ExprKind::StructInit:
        for (auto &fi : e->fieldInits)
            foldStaticInit(fi.value, fi.value->resolvedType, ev);
        return;
    case ExprKind::ArrayInit:
        for (Expr *element : e->elements)
            foldStaticInit(element, ty->isArray() ? ty->elemType : element->resolvedType, ev);
        return;
    case ExprKind::ArrayRepeat:
        foldStaticInit(e->lhs, ty->isArray() ? ty->elemType : e->lhs->resolvedType, ev);
        return;
    case ExprKind::Path:
        if (e->bindingKind == BindingKind::Function)
            return; // address of a function
        break;
    case ExprKind::Cast: {
        const Expr *inner = e->lhs;
        while (inner->kind == ExprKind::Paren)
            inner = inner->lhs;
        if (inner->kind == ExprKind::Null || inner->kind == ExprKind::CStringLit ||
            (inner->kind == ExprKind::Path && inner->bindingKind == BindingKind::Function))
        {
            return;
        }
        break;
    }
    default:
        break;
    }

    auto value = ev.eval(e, ty);
    if (!value)
        return;
    if (value->kind == ConstValue::Kind::Float)
    {
        e->staticValueKind = Expr::StaticValueKind::Float;
        e->staticFloat = value->floatVal;
        return;
    }
    e->staticValueKind = (value->kind == ConstValue::Kind::Int && value->isSigned) ? Expr::StaticValueKind::Int
                                                                                  : Expr::StaticValueKind::UInt;
    e->staticBits = value->kind == ConstValue::Kind::Bool ? (value->boolVal ? 1 : 0) : value->intBits;
}

void Sema::validateMainFn(const FnDecl *fn)
{
    if (fn->isGeneric())
    {
        diags_.error(DiagID::InvalidMainSignature, fn->nameRange, "'main' cannot be generic");
        return;
    }
    bool okRet =
        fn->resolvedRetType &&
        (fn->resolvedRetType->isUnit() ||
         (fn->resolvedRetType->isInt() && fn->resolvedRetType->bitWidth == 32 && fn->resolvedRetType->isSigned));
    if (!okRet)
    {
        diags_.error(DiagID::InvalidMainSignature, fn->nameRange, "'main' must return 'i32' or '()'");
    }
}

// ---------------------------------------------------------------------------
// Method & Generic Instantiation
// ---------------------------------------------------------------------------

const MethodDecl *Sema::findMethod(const StructDecl *sd, const std::string &name, const ImplBlock **outImpl) const
{
    auto it = implMethods_.find(sd);
    if (it == implMethods_.end())
        return nullptr;
    for (const auto &entry : it->second)
    {
        if (entry.method->name == name)
        {
            if (outImpl)
                *outImpl = entry.impl;
            return entry.method;
        }
    }
    return nullptr;
}

FnDecl *Sema::instantiateFunction(const FnDecl *tmpl, const std::vector<GenericArgVal> &args, SourceRange useRange)
{
    if (!tmpl || !tmpl->isGeneric())
        return const_cast<FnDecl *>(tmpl);
    std::string sym = Monomorphizer::mangleFn(tmpl, args);
    if (FnDecl *existing = mono_.lookupFnInst(sym))
        return existing;
    if (monoDepth_ >= Monomorphizer::kMaxGenericDepth)
    {
        diags_.error(DiagID::GenericDepthExceeded, useRange,
                     "generic instantiation recursion limit exceeded for '" + tmpl->name + "'");
        return nullptr;
    }
    auto *inst = ctx_.create<FnDecl>();
    inst->rawAttrs = tmpl->rawAttrs;
    inst->attrs = tmpl->attrs;
    inst->name = tmpl->name;
    inst->range = tmpl->range;
    inst->nameRange = tmpl->nameRange;
    inst->abi = tmpl->abi;
    inst->isVariadic = tmpl->isVariadic;
    inst->isMonomorphized = true;
    inst->sourceFileID = tmpl->sourceFileID;
    inst->symbolName = sym;
    for (const auto &p : tmpl->params)
    {
        ParamDecl np;
        np.name = p.name;
        np.range = p.range;
        np.type = ctx_.cloneTypeExpr(p.type);
        np.resolvedType = substituteType(p.resolvedType, tmpl->genericParams, args);
        inst->params.push_back(std::move(np));
    }
    inst->retType = ctx_.cloneTypeExpr(tmpl->retType);
    inst->resolvedRetType = substituteType(tmpl->resolvedRetType, tmpl->genericParams, args);
    std::vector<TypePtr> ptypes;
    for (const auto &p : inst->params)
        ptypes.push_back(p.resolvedType);
    inst->resolvedFnType =
        ctx_.types().getFnPtrType(std::move(ptypes), inst->resolvedRetType, inst->isVariadic, inst->abi);
    inst->body = ctx_.cloneExpr(tmpl->body);
    mono_.enqueueFnInst({tmpl, inst, args, sym});
    return inst;
}

MethodDecl *Sema::instantiateMethod(const MethodDecl *tmpl, TypePtr ownerSelfTy,
                                    const std::vector<GenericArgVal> &ownerArgs,
                                    const std::vector<GenericArgVal> &methodArgs, SourceRange useRange)
{
    if (!tmpl)
        return nullptr;
    std::string sym = Monomorphizer::mangleMethod(tmpl->ownerStruct, ownerArgs, tmpl, methodArgs);
    if (MethodDecl *existing = mono_.lookupMethodInst(sym))
        return existing;
    if (monoDepth_ >= Monomorphizer::kMaxGenericDepth)
    {
        diags_.error(DiagID::GenericDepthExceeded, useRange,
                     "generic instantiation recursion limit exceeded for method '" + tmpl->name + "'");
        return nullptr;
    }
    auto *inst = ctx_.create<MethodDecl>();
    inst->rawAttrs = tmpl->rawAttrs;
    inst->attrs = tmpl->attrs;
    inst->name = tmpl->name;
    inst->range = tmpl->range;
    inst->nameRange = tmpl->nameRange;
    inst->receiver = tmpl->receiver;
    inst->receiverRange = tmpl->receiverRange;
    inst->isVariadic = tmpl->isVariadic;
    inst->isMonomorphized = true;
    inst->sourceFileID = tmpl->sourceFileID;
    inst->ownerStruct = tmpl->ownerStruct;
    inst->ownerSelfType = ownerSelfTy;
    inst->ownerGenericArgs = ownerArgs;
    inst->symbolName = sym;
    for (const auto &p : tmpl->params)
    {
        ParamDecl np;
        np.name = p.name;
        np.range = p.range;
        np.type = ctx_.cloneTypeExpr(p.type);
        inst->params.push_back(std::move(np));
    }
    inst->retType = ctx_.cloneTypeExpr(tmpl->retType);
    inst->body = ctx_.cloneExpr(tmpl->body);
    mono_.enqueueMethodInst({tmpl, inst, ownerSelfTy, ownerArgs, methodArgs, sym});
    return inst;
}

void Sema::processMonomorphizationQueue(TranslationUnit *tu)
{
    (void)tu;
    PendingFnInst fnItem;
    PendingMethodInst mItem;
    while (true)
    {
        if (mono_.popFnInst(fnItem))
        {
            ++monoDepth_;
            checkFnBody(fnItem.instDecl, &fnItem.templateDecl->genericParams, &fnItem.args);
            --monoDepth_;
        }
        else if (mono_.popMethodInst(mItem))
        {
            ++monoDepth_;
            const ImplBlock *impl = nullptr;
            findMethod(mItem.templateDecl->ownerStruct, mItem.templateDecl->name, &impl);
            std::vector<GenericParam> allParams;
            std::vector<GenericArgVal> allArgs;
            if (impl)
            {
                for (const auto &gp : impl->genericParams)
                    allParams.push_back(gp);
            }
            for (const auto &a : mItem.ownerArgs)
                allArgs.push_back(a);
            for (const auto &gp : mItem.templateDecl->genericParams)
                allParams.push_back(gp);
            for (const auto &a : mItem.methodArgs)
                allArgs.push_back(a);

            // Resolve concrete param/ret types under active substitutions
            auto savedTypeSubs = activeTypeSubs_;
            auto savedConstSubs = activeConstSubs_;
            activeTypeSubs_.clear();
            activeConstSubs_.clear();
            for (size_t i = 0; i < allParams.size() && i < allArgs.size(); ++i)
            {
                if (allParams[i].isConst)
                {
                    activeConstSubs_[allParams[i].name] = allArgs[i].constArg;
                }
                else
                {
                    activeTypeSubs_[allParams[i].name] = allArgs[i].typeArg;
                }
            }
            scopes_.push();
            scopes_.insertType(
                {TypeSymbolKind::SelfType, "Self", mItem.templateDecl->ownerStruct, mItem.ownerSelfType, 0});
            std::vector<TypePtr> ptypes;
            if (mItem.instDecl->receiver == ReceiverKind::SelfValue)
                ptypes.push_back(mItem.ownerSelfType);
            else if (mItem.instDecl->receiver == ReceiverKind::SelfPtr)
            {
                ptypes.push_back(ctx_.types().getPtrType(mItem.ownerSelfType, false));
            }
            for (auto &p : mItem.instDecl->params)
            {
                p.resolvedType = resolveTypeExpr(p.type);
                ptypes.push_back(p.resolvedType);
            }
            mItem.instDecl->resolvedRetType =
                mItem.instDecl->retType ? resolveTypeExpr(mItem.instDecl->retType) : ctx_.types().unitTy();
            mItem.instDecl->resolvedFnType = ctx_.types().getFnPtrType(
                std::move(ptypes), mItem.instDecl->resolvedRetType, mItem.instDecl->isVariadic, AbiKind::Krust);
            scopes_.pop();
            activeTypeSubs_ = savedTypeSubs;
            activeConstSubs_ = savedConstSubs;

            checkMethodBody(mItem.instDecl, &allParams, &allArgs);
            --monoDepth_;
        }
        else
        {
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// Function & Method body checking
// ---------------------------------------------------------------------------

void Sema::checkFnBody(FnDecl *fn, const std::vector<GenericParam> *extraParams,
                       const std::vector<GenericArgVal> *extraArgs)
{
    auto savedTypeSubs = activeTypeSubs_;
    auto savedConstSubs = activeConstSubs_;
    activeTypeSubs_.clear();
    activeConstSubs_.clear();

    scopes_.push();
    FnContext fc;
    fc.returnType = fn->resolvedRetType;
    fc.isVariadic = fn->isVariadic;
    fc.isGenericBody = fn->isGeneric();
    fc.unifier = std::make_unique<TypeUnifier>(ctx_.types());
    if (!fn->params.empty())
        fc.lastFixedParamName = fn->params.back().name;

    if (extraParams && extraArgs)
    {
        for (size_t i = 0; i < extraParams->size() && i < extraArgs->size(); ++i)
        {
            if ((*extraParams)[i].isConst)
            {
                activeConstSubs_[(*extraParams)[i].name] = (*extraArgs)[i].constArg;
                scopes_.insertValue({BindingKind::ConstGeneric, (*extraParams)[i].name, (*extraArgs)[i].constArg.type,
                                     nullptr, (*extraArgs)[i].constArg.bits});
            }
            else
            {
                activeTypeSubs_[(*extraParams)[i].name] = (*extraArgs)[i].typeArg;
                scopes_.insertType({TypeSymbolKind::GenericParam, (*extraParams)[i].name, nullptr,
                                    (*extraArgs)[i].typeArg, static_cast<uint32_t>(i)});
            }
        }
    }
    else
    {
        for (uint32_t i = 0; i < fn->genericParams.size(); ++i)
        {
            auto &gp = fn->genericParams[i];
            if (gp.isConst)
            {
                scopes_.insertValue({BindingKind::ConstGeneric, gp.name, gp.resolvedConstType, nullptr, 0});
            }
            else
            {
                TypePtr gpt = ctx_.types().getGenericParamType(gp.name, i);
                scopes_.insertType({TypeSymbolKind::GenericParam, gp.name, nullptr, gpt, i});
            }
        }
    }

    for (auto &p : fn->params)
    {
        scopes_.insertValue({BindingKind::Param, p.name, p.resolvedType, &p});
    }

    fnStack_.push_back(std::move(fc));
    TypePtr bodyTy = checkBlock(fn->body, fn->resolvedRetType, false);
    if (!bodyTy->isError() && !fn->resolvedRetType->isUnit())
    {
        // Check if body ends with explicit return (diverging) — allow empty tail after return
        bool endsWithReturn = false;
        if (fn->body && !fn->body->tailExpr && !fn->body->stmts.empty())
        {
            Stmt *last = fn->body->stmts.back();
            if (last->kind == StmtKind::Return)
                endsWithReturn = true;
            if (last->kind == StmtKind::Expr && last->expr && last->expr->kind == ExprKind::Loop)
            {
                endsWithReturn = true;
            }
        }
        if (!endsWithReturn && !curFn()->unifier->unifyAssignable(bodyTy, fn->resolvedRetType))
        {
            diags_.error(DiagID::TypeMismatch, fn->body->range,
                         "function '" + fn->name + "' expects return type '" + fn->resolvedRetType->toString() +
                             "', found '" + curFn()->unifier->resolveFinal(bodyTy)->toString() + "'");
        }
    }
    finalizeCurrentFn();
    fnStack_.pop_back();
    scopes_.pop();

    activeTypeSubs_ = savedTypeSubs;
    activeConstSubs_ = savedConstSubs;
}

void Sema::checkMethodBody(MethodDecl *m, const std::vector<GenericParam> *allParams,
                           const std::vector<GenericArgVal> *allArgs)
{
    auto savedTypeSubs = activeTypeSubs_;
    auto savedConstSubs = activeConstSubs_;
    activeTypeSubs_.clear();
    activeConstSubs_.clear();

    scopes_.push();
    FnContext fc;
    fc.returnType = m->resolvedRetType;
    fc.isVariadic = m->isVariadic;
    fc.isMethod = true;
    fc.ownerStruct = m->ownerStruct;
    fc.ownerSelfType = m->ownerSelfType;
    fc.isGenericBody = (allParams == nullptr) && (m->isGeneric() || (m->ownerStruct && m->ownerStruct->isGeneric()));
    fc.unifier = std::make_unique<TypeUnifier>(ctx_.types());
    if (!m->params.empty())
        fc.lastFixedParamName = m->params.back().name;

    if (allParams && allArgs)
    {
        for (size_t i = 0; i < allParams->size() && i < allArgs->size(); ++i)
        {
            if ((*allParams)[i].isConst)
            {
                activeConstSubs_[(*allParams)[i].name] = (*allArgs)[i].constArg;
                scopes_.insertValue({BindingKind::ConstGeneric, (*allParams)[i].name, (*allArgs)[i].constArg.type,
                                     nullptr, (*allArgs)[i].constArg.bits});
            }
            else
            {
                activeTypeSubs_[(*allParams)[i].name] = (*allArgs)[i].typeArg;
                scopes_.insertType({TypeSymbolKind::GenericParam, (*allParams)[i].name, nullptr, (*allArgs)[i].typeArg,
                                    static_cast<uint32_t>(i)});
            }
        }
    }
    else
    {
        const ImplBlock *impl = nullptr;
        findMethod(m->ownerStruct, m->name, &impl);
        uint32_t idx = 0;
        if (impl)
        {
            for (const auto &gp : impl->genericParams)
            {
                if (gp.isConst)
                {
                    scopes_.insertValue({BindingKind::ConstGeneric, gp.name, gp.resolvedConstType, nullptr, 0});
                }
                else
                {
                    TypePtr gpt = ctx_.types().getGenericParamType(gp.name, idx++);
                    scopes_.insertType({TypeSymbolKind::GenericParam, gp.name, nullptr, gpt, idx - 1});
                }
            }
        }
        for (const auto &gp : m->genericParams)
        {
            if (gp.isConst)
            {
                scopes_.insertValue({BindingKind::ConstGeneric, gp.name, gp.resolvedConstType, nullptr, 0});
            }
            else
            {
                TypePtr gpt = ctx_.types().getGenericParamType(gp.name, idx++);
                scopes_.insertType({TypeSymbolKind::GenericParam, gp.name, nullptr, gpt, idx - 1});
            }
        }
    }

    scopes_.insertType({TypeSymbolKind::SelfType, "Self", m->ownerStruct, m->ownerSelfType, 0});

    static ParamDecl selfValueParam; // placeholder pointer replaced cleanly per method via local storage
    (void)selfValueParam;
    ParamDecl *selfParam = ctx_.create<ParamDecl>();
    selfParam->name = "self";
    selfParam->range = m->receiverRange;
    if (m->receiver == ReceiverKind::SelfValue)
    {
        selfParam->resolvedType = m->ownerSelfType;
        selfParam->isSelfValue = true;
        scopes_.insertValue({BindingKind::Param, "self", m->ownerSelfType, selfParam});
    }
    else if (m->receiver == ReceiverKind::SelfPtr)
    {
        selfParam->resolvedType = ctx_.types().getPtrType(m->ownerSelfType, false);
        selfParam->isSelfPtr = true;
        scopes_.insertValue({BindingKind::Param, "self", selfParam->resolvedType, selfParam});
    }

    for (auto &p : m->params)
    {
        scopes_.insertValue({BindingKind::Param, p.name, p.resolvedType, &p});
    }

    fnStack_.push_back(std::move(fc));
    TypePtr bodyTy = checkBlock(m->body, m->resolvedRetType, false);
    if (!bodyTy->isError() && !m->resolvedRetType->isUnit())
    {
        bool endsWithReturn = false;
        if (m->body && !m->body->tailExpr && !m->body->stmts.empty())
        {
            if (m->body->stmts.back()->kind == StmtKind::Return)
                endsWithReturn = true;
        }
        if (!endsWithReturn && !curFn()->unifier->unifyAssignable(bodyTy, m->resolvedRetType))
        {
            diags_.error(DiagID::TypeMismatch, m->body->range,
                         "method '" + m->name + "' expects return type '" + m->resolvedRetType->toString() +
                             "', found '" + curFn()->unifier->resolveFinal(bodyTy)->toString() + "'");
        }
    }
    finalizeCurrentFn();
    fnStack_.pop_back();
    scopes_.pop();

    activeTypeSubs_ = savedTypeSubs;
    activeConstSubs_ = savedConstSubs;
}

void Sema::finalizeCurrentFn()
{
    auto *fc = curFn();
    fc->unifier->finalizeDefaults();

    // Patch all typed expressions and statements to concrete final types
    for (Expr *e : fc->typedExprs)
    {
        if (e->resolvedType)
        {
            e->resolvedType = fc->unifier->resolveFinal(e->resolvedType);
        }
        if (e->resolvedAggregateType)
        {
            e->resolvedAggregateType = fc->unifier->resolveFinal(e->resolvedAggregateType);
        }
    }
    for (Stmt *s : fc->typedStmts)
    {
        if (s->resolvedVarType)
        {
            s->resolvedVarType = fc->unifier->resolveFinal(s->resolvedVarType);
        }
    }

    checkIntLiteralRanges(fc->typedExprs);

    // Resolve deferred generic call instantiations after local inference finishes
    if (!fc->isGenericBody)
    {
        for (const auto &pc : fc->pendingCalls)
        {
            std::vector<GenericArgVal> finalArgs;
            bool ok = true;
            for (size_t i = 0; i < pc.argIsConst.size(); ++i)
            {
                if (pc.argIsConst[i])
                {
                    finalArgs.push_back(pc.constArgs[i]);
                }
                else
                {
                    TypePtr t = fc->unifier->resolveFinal(pc.argTypeVars[i]);
                    if (!t || t->isError() || t->containsTypeVar())
                    {
                        diags_.error(DiagID::CannotInferType, pc.expr->range,
                                     "cannot infer generic type argument; specify explicitly with turbofish '::<...>'");
                        ok = false;
                        break;
                    }
                    finalArgs.push_back(GenericArgVal::fromType(t));
                }
            }
            if (!ok)
                continue;
            if (!pc.isMethod && pc.fnTemplate)
            {
                if (FnDecl *inst = instantiateFunction(pc.fnTemplate, finalArgs, pc.expr->range))
                {
                    pc.expr->resolvedCalleeSymbol = inst->symbolName;
                    pc.expr->resolvedFnInst = inst;
                }
            }
            else if (pc.isMethod && pc.methodTemplate)
            {
                if (MethodDecl *inst =
                        instantiateMethod(pc.methodTemplate, pc.ownerSelfType, pc.ownerArgs, finalArgs, pc.expr->range))
                {
                    pc.expr->resolvedCalleeSymbol = inst->symbolName;
                    pc.expr->resolvedMethodInst = inst;
                }
            }
        }
    }
}

void Sema::checkIntLiteralRanges(const std::vector<Expr *> &exprs)
{
    auto stripParens = [](const Expr *x) {
        while (x && x->kind == ExprKind::Paren)
            x = x->lhs;
        return x;
    };
    std::unordered_set<const Expr *> negated;
    for (const Expr *e : exprs)
    {
        if (e->kind == ExprKind::Unary && e->op == TokenKind::Minus)
            negated.insert(stripParens(e->lhs));
    }
    for (const Expr *e : exprs)
    {
        if (e->kind != ExprKind::IntLit)
            continue;
        TypePtr ty = e->resolvedType;
        if (!ty || !ty->isInt() || ty->bitWidth >= 128)
            continue;
        KrustU128 one = 1;
        KrustU128 limit = ty->isSigned ? (one << (ty->bitWidth - 1)) - 1 : (one << ty->bitWidth) - 1;
        // The minimum of a signed type is written as the negation of max + 1.
        if (ty->isSigned && negated.count(e))
            limit += 1;
        if (e->intVal > limit && outOfRangeLiterals_.insert(e).second)
        {
            diags_.error(DiagID::LiteralOutOfRange, e->range,
                         "integer literal is out of range for '" + ty->toString() + "'");
        }
    }
}

// ---------------------------------------------------------------------------
// Statements & Blocks
// ---------------------------------------------------------------------------

TypePtr Sema::checkBlock(Expr *blk, TypePtr expectedType, bool pushNewScope)
{
    if (!blk)
        return ctx_.types().unitTy();
    if (pushNewScope)
        scopes_.push();

    for (Stmt *s : blk->stmts)
    {
        checkStmt(s);
    }
    TypePtr result = ctx_.types().unitTy();
    if (blk->tailExpr)
    {
        result = checkExpr(blk->tailExpr, expectedType);
    }

    if (pushNewScope)
        scopes_.pop();
    blk->resolvedType = result;
    curFn()->typedExprs.push_back(blk);
    return result;
}

void Sema::checkStmt(Stmt *s)
{
    if (!s)
        return;
    auto *fc = curFn();
    auto &tc = ctx_.types();

    switch (s->kind)
    {
    case StmtKind::Empty:
        return;
    case StmtKind::ConstItem: {
        ConstDecl *cd = s->constDecl;
        cd->resolvedType = resolveTypeExpr(cd->type);
        checkNoVoidValue(cd->resolvedType, cd->type->range, "a const type");
        ConstEvaluator ev(tc, layout_, diags_, scopes_, [this](TypeExpr *te) { return resolveTypeExpr(te); });
        auto val = ev.eval(cd->valueExpr, cd->resolvedType);
        if (val && checkConstFits(cd, *val))
        {
            cd->evaluated = true;
            cd->resolvedIntVal = val->intBits;
            cd->resolvedFloatVal = val->floatVal;
            cd->resolvedBoolVal = val->boolVal;
        }
        scopes_.insertValue({BindingKind::Const, cd->name, cd->resolvedType, cd});
        return;
    }
    case StmtKind::Let: {
        TypePtr annTy = s->varType ? resolveTypeExpr(s->varType) : nullptr;
        if (annTy)
            checkNoVoidValue(annTy, s->varType->range, "a variable type");

        if (!s->initExpr)
        {
            if (!annTy)
            {
                diags_.error(DiagID::UninitializedLetWithoutType, s->range,
                             "uninitialized 'let' binding '" + s->varName + "' requires an explicit type annotation");
                s->resolvedVarType = tc.errorTy();
            }
            else
            {
                s->resolvedVarType = annTy;
                s->isUninitialized = true;
            }
        }
        else
        {
            TypePtr initTy = checkExpr(s->initExpr, annTy);
            if (annTy)
            {
                if (!fc->unifier->unifyAssignable(initTy, annTy))
                {
                    diags_.error(DiagID::TypeMismatch, s->initExpr->range,
                                 "expected '" + annTy->toString() + "', found '" +
                                     fc->unifier->resolveFinal(initTy)->toString() + "'");
                }
                else if (initTy->isPtr() && annTy->isPtr() && !initTy->isConstPtr && annTy->isConstPtr)
                {
                    s->initExpr->resolvedHasImplicitConstConv = true;
                }
                s->resolvedVarType = annTy;
            }
            else
            {
                s->resolvedVarType = fc->unifier->resolve(initTy);
                if (s->resolvedVarType->isTypeVar() && s->resolvedVarType->typeVarKind == TypeVarKind::Ptr)
                {
                    diags_.error(DiagID::CannotInferType, s->range,
                                 "cannot infer pointer type for 'null'; use 'null::<T>()' or add a type annotation");
                    s->resolvedVarType = tc.errorTy();
                }
            }
        }
        fc->typedStmts.push_back(s);
        if (!s->isWildcard)
        {
            scopes_.setValue({BindingKind::Local, s->varName, s->resolvedVarType, s, 0, s});
            fc->localLets.push_back(s);
        }
        return;
    }
    case StmtKind::Return: {
        if (!s->expr)
        {
            if (!fc->returnType->isUnit() && !fc->returnType->isError())
            {
                diags_.error(DiagID::MissingReturnValue, s->range,
                             "missing return value; expected '" + fc->returnType->toString() + "'");
            }
        }
        else
        {
            TypePtr rt = checkExpr(s->expr, fc->returnType);
            if (!fc->unifier->unifyAssignable(rt, fc->returnType))
            {
                diags_.error(DiagID::TypeMismatch, s->expr->range,
                             "return type mismatch: expected '" + fc->returnType->toString() + "', found '" +
                                 fc->unifier->resolveFinal(rt)->toString() + "'");
            }
            else if (rt->isPtr() && fc->returnType->isPtr() && !rt->isConstPtr && fc->returnType->isConstPtr)
            {
                s->expr->resolvedHasImplicitConstConv = true;
            }
        }
        return;
    }
    case StmtKind::Break: {
        if (fc->loopDepth <= 0)
        {
            diags_.error(DiagID::BreakOutsideLoop, s->range, "'break' outside of a loop");
            return;
        }
        if (s->expr)
        {
            TypePtr bt = fc->loopBreakTypes.back();
            TypePtr et = checkExpr(s->expr, bt);
            if (!fc->unifier->unifyAssignable(et, bt))
            {
                diags_.error(DiagID::TypeMismatch, s->expr->range,
                             "mismatched 'break' value type: expected '" + fc->unifier->resolveFinal(bt)->toString() +
                                 "', found '" + fc->unifier->resolveFinal(et)->toString() + "'");
            }
        }
        else
        {
            TypePtr bt = fc->loopBreakTypes.back();
            if (!fc->unifier->unifyAssignable(tc.unitTy(), bt))
            {
                diags_.error(DiagID::TypeMismatch, s->range,
                             "mismatched 'break' value type: expected '" + fc->unifier->resolveFinal(bt)->toString() +
                                 "', found '()'");
            }
        }
        return;
    }
    case StmtKind::Continue:
        if (fc->loopDepth <= 0)
        {
            diags_.error(DiagID::ContinueOutsideLoop, s->range, "'continue' outside of a loop");
        }
        return;
    case StmtKind::Expr:
        checkExpr(s->expr, nullptr);
        return;
    }
}

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

TypePtr Sema::checkExpr(Expr *e, TypePtr expectedType)
{
    if (!e)
        return ctx_.types().errorTy();
    auto *fc = curFn();
    auto &tc = ctx_.types();
    TypePtr result = tc.errorTy();

    switch (e->kind)
    {
    case ExprKind::IntLit: {
        if (!e->numSuffix.empty())
        {
            result = tc.lookupPrimitive(e->numSuffix);
            if (!result || !result->isInt())
                result = tc.i32Ty();
        }
        else
        {
            result = tc.freshTypeVar(TypeVarKind::Int);
            if (expectedType)
            {
                TypePtr exp = fc->unifier->resolve(expectedType);
                if (exp && (exp->isInt() || (exp->isTypeVar() && exp->typeVarKind == TypeVarKind::Int)))
                {
                    fc->unifier->unify(result, exp);
                }
            }
        }
        break;
    }
    case ExprKind::FloatLit: {
        if (!e->numSuffix.empty())
        {
            result = tc.lookupPrimitive(e->numSuffix);
            if (!result || !result->isFloat())
                result = tc.f64Ty();
        }
        else
        {
            result = tc.freshTypeVar(TypeVarKind::Float);
            if (expectedType)
            {
                TypePtr exp = fc->unifier->resolve(expectedType);
                if (exp && (exp->isFloat() || (exp->isTypeVar() && exp->typeVarKind == TypeVarKind::Float)))
                {
                    fc->unifier->unify(result, exp);
                }
            }
        }
        break;
    }
    case ExprKind::BoolLit:
        result = tc.boolTy();
        break;
    case ExprKind::ByteLit:
        result = tc.u8Ty();
        break;
    case ExprKind::CStringLit:
        result = tc.getPtrType(tc.u8Ty(), true); // const *u8
        break;
    case ExprKind::Null: {
        if (!e->genericArgs.empty())
        {
            if (e->genericArgs.size() != 1 || e->genericArgs[0].isConst || !e->genericArgs[0].typeArg)
            {
                diags_.error(DiagID::InvalidGenericArity, e->range, "null::<T>() requires exactly one type argument");
                result = tc.errorTy();
            }
            else
            {
                TypePtr t = resolveTypeExpr(e->genericArgs[0].typeArg);
                result = tc.getPtrType(t, false);
            }
        }
        else
        {
            TypePtr pvar = tc.freshTypeVar(TypeVarKind::Ptr);
            if (expectedType)
            {
                TypePtr exp = fc->unifier->resolve(expectedType);
                if (exp && (exp->isPtr() || exp->isFnPtr()))
                {
                    fc->unifier->unify(pvar, exp);
                    result = exp;
                }
                else
                {
                    result = pvar;
                }
            }
            else
            {
                result = pvar;
            }
        }
        break;
    }
    case ExprKind::Paren:
        result = checkExpr(e->lhs, expectedType);
        e->isLValue = e->lhs->isLValue;
        e->isConstLValue = e->lhs->isConstLValue;
        e->resolvedAccessAlign = e->lhs->resolvedAccessAlign;
        break;
    case ExprKind::Path:
        result = checkPathExpr(e, expectedType);
        break;
    case ExprKind::Unary:
        result = checkUnaryExpr(e, expectedType);
        break;
    case ExprKind::Binary:
        result = checkBinaryExpr(e, expectedType);
        break;
    case ExprKind::Cast:
        result = checkCastExpr(e);
        break;
    case ExprKind::Call:
        result = checkCallExpr(e, expectedType);
        break;
    case ExprKind::Member:
        result = checkMemberExpr(e);
        break;
    case ExprKind::MethodCall:
        result = checkMethodCallExpr(e, expectedType);
        break;
    case ExprKind::Index:
        result = checkIndexExpr(e);
        break;
    case ExprKind::StructInit:
        result = checkStructInitExpr(e, expectedType);
        break;
    case ExprKind::ArrayInit:
        result = checkArrayInitExpr(e, expectedType);
        break;
    case ExprKind::ArrayRepeat:
        result = checkArrayRepeatExpr(e, expectedType);
        break;
    case ExprKind::SizeOf:
    case ExprKind::AlignOf:
        result = checkSizeOrAlignOfExpr(e);
        break;
    case ExprKind::OffsetOf:
        result = checkOffsetOfExpr(e);
        break;
    case ExprKind::VaStart:
    case ExprKind::VaArg:
    case ExprKind::VaCopy:
    case ExprKind::VaEnd:
        result = checkVaIntrinsicExpr(e);
        break;
    case ExprKind::Block:
        result = checkBlock(e, expectedType, true);
        break;
    case ExprKind::If:
        result = checkIfExpr(e, expectedType);
        break;
    case ExprKind::While:
        result = checkWhileExpr(e);
        break;
    case ExprKind::Loop:
        result = checkLoopExpr(e);
        break;
    case ExprKind::Match:
        result = checkMatchExpr(e, expectedType);
        break;
    }

    e->resolvedType = result;
    fc->typedExprs.push_back(e);
    return result;
}

TypePtr Sema::checkPathExpr(Expr *e, TypePtr expectedType)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    (void)expectedType;

    if (e->path.size() == 1)
    {
        const std::string &name = e->path[0].name;
        ValueSymbol *sym = scopes_.lookupValue(name);
        if (!sym)
        {
            diags_.error(DiagID::UndefinedSymbol, e->range, "use of undeclared identifier '" + name + "'");
            return tc.errorTy();
        }
        e->bindingKind = sym->kind;
        e->resolvedDecl = sym->decl;
        if (sym->letStmt)
            sym->letStmt->used = true;

        if (sym->kind == BindingKind::Local || sym->kind == BindingKind::Param)
        {
            e->isLValue = true;
            e->isConstLValue = false;
            return sym->type ? sym->type : tc.errorTy();
        }
        if (sym->kind == BindingKind::Static)
        {
            e->isLValue = true;
            e->isConstLValue = false;
            return sym->type ? sym->type : tc.errorTy();
        }
        if (sym->kind == BindingKind::Const)
        {
            return sym->type ? sym->type : tc.errorTy();
        }
        if (sym->kind == BindingKind::ConstGeneric)
        {
            e->resolvedConstGenericVal = sym->constGenericVal;
            return sym->type ? sym->type : tc.usizeTy();
        }
        if (sym->kind == BindingKind::Function)
        {
            auto *fn = static_cast<const FnDecl *>(sym->decl);
            if (fn->isGeneric())
            {
                if (!e->path[0].genericArgs.empty())
                {
                    std::vector<GenericArgVal> gargs;
                    if (!resolveGenericArgsForParams(fn->genericParams, e->path[0].genericArgs, gargs, e->range))
                    {
                        return tc.errorTy();
                    }
                    bool hasGenericParam = false;
                    for (const auto &ga : gargs)
                    {
                        if (ga.isType && ga.typeArg && ga.typeArg->containsGenericOrUnresolved())
                        {
                            hasGenericParam = true;
                        }
                    }
                    if (!fc->isGenericBody && !hasGenericParam)
                    {
                        if (FnDecl *inst = instantiateFunction(fn, gargs, e->range))
                        {
                            e->resolvedCalleeSymbol = inst->symbolName;
                            e->resolvedFnInst = inst;
                        }
                    }
                    return substituteType(fn->resolvedFnType, fn->genericParams, gargs);
                }
                return fn->resolvedFnType; // call site will infer or report error
            }
            e->resolvedCalleeSymbol = fn->symbolName;
            return fn->resolvedFnType;
        }
    }

    if (e->path.size() == 2)
    {
        const std::string &typeName = e->path[0].name;
        const std::string &member = e->path[1].name;

        // Enum::Variant
        if (auto it = enums_.find(typeName); it != enums_.end())
        {
            const EnumDecl *ed = it->second;
            for (uint32_t i = 0; i < ed->variants.size(); ++i)
            {
                if (ed->variants[i].name == member)
                {
                    e->bindingKind = BindingKind::EnumVariant;
                    e->resolvedDecl = ed;
                    e->resolvedIndex = i;
                    return tc.getEnumType(ed);
                }
            }
            diags_.error(DiagID::MemberNotFound, e->path[1].range,
                         "enum '" + typeName + "' has no variant '" + member + "'");
            return tc.errorTy();
        }

        // Struct::<Args>::assoc_fn
        StructDecl *sd = nullptr;
        TypePtr selfTy = nullptr;
        std::vector<GenericArgVal> ownerArgs;
        if (typeName == "Self" && fc->ownerStruct)
        {
            sd = const_cast<StructDecl *>(fc->ownerStruct);
            selfTy = fc->ownerSelfType;
            ownerArgs = selfTy->genericArgs;
        }
        else if (auto it = structs_.find(typeName); it != structs_.end())
        {
            sd = it->second;
            if (sd->isGeneric())
            {
                if (!resolveGenericArgsForParams(sd->genericParams, e->path[0].genericArgs, ownerArgs, e->range))
                {
                    return tc.errorTy();
                }
                selfTy = tc.getStructType(sd, ownerArgs);
                if (!selfTy->containsGenericOrUnresolved() && !selfTy->containsTypeVar())
                {
                    mono_.recordAggregate(selfTy);
                }
            }
            else
            {
                selfTy = tc.getStructType(sd);
            }
        }
        if (sd)
        {
            const ImplBlock *impl = nullptr;
            const MethodDecl *m = findMethod(sd, member, &impl);
            if (!m)
            {
                diags_.error(DiagID::MemberNotFound, e->path[1].range,
                             "no associated function '" + member + "' found on struct '" + sd->name + "'");
                return tc.errorTy();
            }
            e->bindingKind = BindingKind::Method;
            e->resolvedDecl = m;
            e->resolvedAggregateType = selfTy;

            std::vector<GenericParam> allParams;
            std::vector<GenericArgVal> allArgs;
            if (impl)
                allParams = impl->genericParams;
            allArgs = ownerArgs;

            std::vector<GenericArgVal> methodArgs;
            if (m->isGeneric() && !e->path[1].genericArgs.empty())
            {
                if (!resolveGenericArgsForParams(m->genericParams, e->path[1].genericArgs, methodArgs, e->range))
                {
                    return tc.errorTy();
                }
            }
            for (const auto &gp : m->genericParams)
                allParams.push_back(gp);
            for (const auto &ma : methodArgs)
                allArgs.push_back(ma);

            bool needsInst = sd->isGeneric() || (impl && !impl->genericParams.empty()) || m->isGeneric();
            bool hasUnresolved = selfTy->containsGenericOrUnresolved();
            for (const auto &ma : methodArgs)
            {
                if (ma.isType && ma.typeArg && ma.typeArg->containsGenericOrUnresolved())
                    hasUnresolved = true;
            }
            if (needsInst && !fc->isGenericBody && !hasUnresolved && (!m->isGeneric() || !methodArgs.empty()))
            {
                if (MethodDecl *inst = instantiateMethod(m, selfTy, ownerArgs, methodArgs, e->range))
                {
                    e->resolvedCalleeSymbol = inst->symbolName;
                    e->resolvedMethodInst = inst;
                }
            }
            else if (!needsInst)
            {
                e->resolvedCalleeSymbol = m->symbolName;
            }
            return substituteType(m->resolvedFnType, allParams, allArgs);
        }
    }

    diags_.error(DiagID::UndefinedSymbol, e->range, "cannot resolve path '" + pathToString(e->path) + "'");
    return tc.errorTy();
}

TypePtr Sema::checkUnaryExpr(Expr *e, TypePtr expectedType)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();

    switch (e->op)
    {
    case TokenKind::Minus: {
        TypePtr sub = checkExpr(e->lhs, expectedType);
        sub = fc->unifier->resolve(sub);
        if (sub->isError())
            return tc.errorTy();
        if (sub->isGenericParam())
        {
            diags_.error(DiagID::GenericOpUnsupported, e->range,
                         "cannot apply unary '-' to unconstrained generic type '" + sub->toString() +
                             "'; Krust does not support traits or behavioral inference");
            return tc.errorTy();
        }
        if (isIntOrIntVar(sub, *fc->unifier) || isFloatOrFloatVar(sub, *fc->unifier))
        {
            return sub;
        }
        diags_.error(DiagID::InvalidUnaryOp, e->range, "cannot apply unary '-' to type '" + sub->toString() + "'");
        return tc.errorTy();
    }
    case TokenKind::Bang: {
        TypePtr sub = checkExpr(e->lhs, expectedType);
        sub = fc->unifier->resolve(sub);
        if (sub->isError())
            return tc.errorTy();
        if (sub->isBool() || isIntOrIntVar(sub, *fc->unifier))
            return sub;
        diags_.error(DiagID::InvalidUnaryOp, e->range, "cannot apply '!' to type '" + sub->toString() + "'");
        return tc.errorTy();
    }
    case TokenKind::Star: {
        TypePtr sub = checkExpr(e->lhs, nullptr);
        sub = fc->unifier->resolve(sub);
        if (sub->isError())
            return tc.errorTy();
        if (!sub->isPtr())
        {
            diags_.error(DiagID::CannotDerefNonPtr, e->range,
                         "cannot dereference non-pointer type '" + sub->toString() + "'");
            return tc.errorTy();
        }
        if (sub->pointee->isVoid())
        {
            diags_.error(DiagID::VoidValueDisallowed, e->range,
                         "cannot dereference opaque '*void' pointer; cast to a concrete pointer first");
            return tc.errorTy();
        }
        if (sub->pointee->isOpaqueAggregate())
        {
            diags_.error(DiagID::VoidValueDisallowed, e->range,
                         "cannot dereference pointer to opaque type '" + sub->pointee->toString() + "'");
            return tc.errorTy();
        }
        e->isLValue = true;
        e->isConstLValue = sub->isConstPtr;
        return sub->pointee;
    }
    case TokenKind::Amp: {
        const Expr *operand = e->lhs;
        while (operand->kind == ExprKind::Paren)
            operand = operand->lhs;
        const Expr *savedOperand = addressOfOperand_;
        addressOfOperand_ = operand;
        TypePtr sub = checkExpr(e->lhs, nullptr);
        addressOfOperand_ = savedOperand;
        if (sub->isError())
            return tc.errorTy();
        if (!e->lhs->isLValue)
        {
            diags_.error(DiagID::InvalidAddressOf, e->range,
                         "cannot take address of a temporary or non-lvalue expression");
            return tc.errorTy();
        }
        // A plain pointer carries no alignment information, so it must not point at an under-aligned
        // field of a packed record.
        if (operand->resolvedAccessAlign > 0)
        {
            TypePtr finalTy = fc->unifier->resolve(sub);
            if (!finalTy->isTypeVar() && !finalTy->isGenericParam() && !finalTy->containsGenericOrUnresolved() &&
                operand->resolvedAccessAlign < layout_.alignOf(finalTy, e->range))
            {
                diags_.error(DiagID::MisalignedFieldRef, e->range,
                             "cannot take the address of an under-aligned field of a packed record; "
                             "copy the value to a local first");
                return tc.errorTy();
            }
        }
        return tc.getPtrType(sub, e->lhs->isConstLValue);
    }
    default:
        return tc.errorTy();
    }
}

TypePtr Sema::checkBinaryExpr(Expr *e, TypePtr expectedType)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    (void)expectedType;

    // Assignment and compound assignment
    if (isAssignOp(e->op))
    {
        TypePtr lt = checkExpr(e->lhs, nullptr);
        if (!e->lhs->isLValue)
        {
            diags_.error(DiagID::NotAssignable, e->lhs->range, "left-hand side of assignment is not assignable");
            return tc.errorTy();
        }
        if (e->lhs->isConstLValue)
        {
            diags_.error(DiagID::CannotModifyConstPtr, e->lhs->range, "cannot assign through a 'const *' pointer");
            return tc.errorTy();
        }
        TypePtr rt = checkExpr(e->rhs, lt);
        if (isCompoundAssign(e->op))
        {
            TokenKind base = compoundBaseOp(e->op);
            TypePtr ltR = fc->unifier->resolve(lt);
            TypePtr rtR = fc->unifier->resolve(rt);
            if (!ltR->isError() && !rtR->isError())
            {
                if (ltR->isGenericParam() || rtR->isGenericParam())
                {
                    diags_.error(DiagID::GenericOpUnsupported, e->range,
                                 "cannot apply operator '" + std::string(tokenKindName(base)) +
                                     "' to unconstrained generic type");
                }
                else if (base == TokenKind::Shl || base == TokenKind::Shr)
                {
                    if (!isIntOrIntVar(ltR, *fc->unifier) || !isIntOrIntVar(rtR, *fc->unifier))
                    {
                        diags_.error(DiagID::InvalidBinaryOp, e->range,
                                     "shift assignment requires integer operands, got '" + ltR->toString() + "' and '" +
                                         rtR->toString() + "'");
                    }
                }
                else if (!fc->unifier->unify(ltR, rtR))
                {
                    diags_.error(DiagID::TypeMismatch, e->range,
                                 "mismatched types in compound assignment: '" + ltR->toString() + "' and '" +
                                     rtR->toString() + "'");
                }
                else
                {
                    TypePtr unified = fc->unifier->resolve(ltR);
                    bool ok = false;
                    if (base == TokenKind::Plus || base == TokenKind::Minus || base == TokenKind::Star ||
                        base == TokenKind::Slash || base == TokenKind::Percent)
                    {
                        ok = isIntOrIntVar(unified, *fc->unifier) || isFloatOrFloatVar(unified, *fc->unifier);
                    }
                    else if (base == TokenKind::Amp || base == TokenKind::Pipe || base == TokenKind::Caret)
                    {
                        ok = isIntOrIntVar(unified, *fc->unifier) || unified->isBool();
                    }
                    if (!ok)
                    {
                        diags_.error(DiagID::InvalidBinaryOp, e->range,
                                     "operator '" + std::string(tokenKindName(e->op)) + "' cannot be applied to '" +
                                         unified->toString() + "'");
                    }
                }
            }
        }
        else
        {
            if (!fc->unifier->unifyAssignable(rt, lt))
            {
                diags_.error(DiagID::TypeMismatch, e->range,
                             "cannot assign value of type '" + fc->unifier->resolveFinal(rt)->toString() + "' to '" +
                                 fc->unifier->resolveFinal(lt)->toString() + "'");
            }
            else if (rt->isPtr() && lt->isPtr() && !rt->isConstPtr && lt->isConstPtr)
            {
                e->rhs->resolvedHasImplicitConstConv = true;
            }
        }
        return tc.unitTy();
    }

    // Logical short-circuit operators
    if (e->op == TokenKind::AmpAmp || e->op == TokenKind::PipePipe)
    {
        TypePtr lt = checkExpr(e->lhs, tc.boolTy());
        TypePtr rt = checkExpr(e->rhs, tc.boolTy());
        if (!exprDiverges(e->lhs) && !fc->unifier->unify(lt, tc.boolTy()))
        {
            diags_.error(DiagID::TypeMismatch, e->lhs->range, "logical operator operand must be 'bool'");
        }
        if (!exprDiverges(e->rhs) && !fc->unifier->unify(rt, tc.boolTy()))
        {
            diags_.error(DiagID::TypeMismatch, e->rhs->range, "logical operator operand must be 'bool'");
        }
        return tc.boolTy();
    }

    TypePtr lt = checkExpr(e->lhs, nullptr);
    TypePtr rt = checkExpr(e->rhs, lt);
    lt = fc->unifier->resolve(lt);
    rt = fc->unifier->resolve(rt);
    if (lt->isError() || rt->isError())
        return tc.errorTy();

    // Disallow behavioral ops on unconstrained generic parameters
    if (lt->isGenericParam() || rt->isGenericParam())
    {
        diags_.error(DiagID::GenericOpUnsupported, e->range,
                     "cannot apply operator '" + std::string(tokenKindName(e->op)) +
                         "' to unconstrained generic type; Krust has no traits or behavioral inference");
        return tc.errorTy();
    }

    // Shift operators allow differing integer widths (e.g. x << 1u8 or x << 4)
    if (e->op == TokenKind::Shl || e->op == TokenKind::Shr)
    {
        if (!isIntOrIntVar(lt, *fc->unifier) || !isIntOrIntVar(rt, *fc->unifier))
        {
            diags_.error(DiagID::InvalidBinaryOp, e->range,
                         "shift operators require integer operands, got '" + lt->toString() + "' and '" +
                             rt->toString() + "'");
            return tc.errorTy();
        }
        return lt;
    }

    // Pointer comparisons (*T == *T, *T == const *T, *T < const *T, etc.)
    if (isComparisonOp(e->op) && lt->isPtr() && rt->isPtr())
    {
        if (!fc->unifier->unifyAssignable(lt, rt) && !fc->unifier->unifyAssignable(rt, lt))
        {
            diags_.error(DiagID::TypeMismatch, e->range,
                         "cannot compare incompatible pointer types '" + lt->toString() + "' and '" + rt->toString() +
                             "'");
        }
        return tc.boolTy();
    }

    if (!fc->unifier->unify(lt, rt))
    {
        diags_.error(DiagID::TypeMismatch, e->range,
                     "mismatched operand types for '" + std::string(tokenKindName(e->op)) + "': '" +
                         fc->unifier->resolveFinal(lt)->toString() + "' and '" +
                         fc->unifier->resolveFinal(rt)->toString() + "'");
        return isComparisonOp(e->op) ? tc.boolTy() : tc.errorTy();
    }
    TypePtr unified = fc->unifier->resolve(lt);

    if (isComparisonOp(e->op))
    {
        if (e->op == TokenKind::EqEq || e->op == TokenKind::BangEq)
        {
            if (isIntOrIntVar(unified, *fc->unifier) || isFloatOrFloatVar(unified, *fc->unifier) || unified->isBool() ||
                unified->isEnum() || unified->isPtr() || unified->isFnPtr())
            {
                return tc.boolTy();
            }
        }
        else
        {
            if (isIntOrIntVar(unified, *fc->unifier) || isFloatOrFloatVar(unified, *fc->unifier) || unified->isPtr())
            {
                return tc.boolTy();
            }
        }
        diags_.error(DiagID::InvalidBinaryOp, e->range,
                     "operator '" + std::string(tokenKindName(e->op)) + "' cannot be applied to '" +
                         unified->toString() + "'");
        return tc.boolTy();
    }

    // Arithmetic / bitwise
    if (e->op == TokenKind::Plus || e->op == TokenKind::Minus || e->op == TokenKind::Star ||
        e->op == TokenKind::Slash || e->op == TokenKind::Percent)
    {
        if (isIntOrIntVar(unified, *fc->unifier) || isFloatOrFloatVar(unified, *fc->unifier))
        {
            return unified;
        }
    }
    else if (e->op == TokenKind::Amp || e->op == TokenKind::Pipe || e->op == TokenKind::Caret)
    {
        if (isIntOrIntVar(unified, *fc->unifier) || unified->isBool())
        {
            return unified;
        }
    }

    diags_.error(DiagID::InvalidBinaryOp, e->range,
                 "operator '" + std::string(tokenKindName(e->op)) + "' cannot be applied to '" + unified->toString() +
                     "'");
    return tc.errorTy();
}

bool Sema::isExplicitCastValid(TypePtr from, TypePtr to) const
{
    if (!from || !to)
        return false;
    if (from->isError() || to->isError())
        return true;
    if (TypeContext::equals(from, to))
        return true;
    if (from->isGenericParam() || to->isGenericParam())
    {
        // Allow pointer <-> pointer casts inside generic templates (e.g. `base as *u8`, `bytes as *T`)
        if (from->isPtr() && to->isPtr())
            return true;
        return false;
    }
    if (from->isNumeric() && to->isNumeric())
        return true;
    if (from->isPtr() && to->isPtr())
        return true; // includes discarding const
    if (from->isPtr() && to->isInt())
        return true;
    if (from->isInt() && to->isPtr())
        return true;
    if (from->isFnPtr() && to->isPtr())
        return true;
    if (from->isPtr() && to->isFnPtr())
        return true;
    if (from->isFnPtr() && to->isInt())
        return true;
    if (from->isInt() && to->isFnPtr())
        return true;
    if (from->isEnum() && to->isInt())
        return true;
    if (from->isInt() && to->isEnum())
        return true;
    if (from->isBool() && to->isInt())
        return true;
    return false;
}

TypePtr Sema::checkCastExpr(Expr *e)
{
    auto *fc = curFn();
    TypePtr target = resolveTypeExpr(e->castType);
    TypePtr src = checkExpr(e->lhs, nullptr);
    TypePtr srcR = fc->unifier->resolveFinal(src);
    if (!srcR->isError() && !target->isError())
    {
        TypePtr srcUnres = fc->unifier->resolve(src);
        if (srcUnres && srcUnres->isTypeVar() && isLiteralLike(e->lhs) && srcUnres->typeVarKind == TypeVarKind::Int)
        {
            if (target->isInt())
            {
                fc->unifier->unify(srcUnres, target);
                return target;
            }
            if (target->isPtr())
            {
                fc->unifier->unify(srcUnres, ctx_.types().usizeTy());
                return target;
            }
            if (target->isEnum() && target->enumDecl && target->enumDecl->resolvedUnderlyingType)
            {
                fc->unifier->unify(srcUnres, target->enumDecl->resolvedUnderlyingType);
                return target;
            }
            if (target->isFloat())
            {
                fc->unifier->unify(srcUnres, ctx_.types().i64Ty());
                return target;
            }
        }
        if (srcUnres && srcUnres->isTypeVar() && isLiteralLike(e->lhs) && srcUnres->typeVarKind == TypeVarKind::Float)
        {
            if (target->isFloat())
            {
                fc->unifier->unify(srcUnres, target);
                return target;
            }
            if (target->isNumeric() || target->isPtr() || target->isEnum())
            {
                return target;
            }
        }
        // If src is an unresolved ?Int / ?Float cast explicitly (e.g. `0 as u64`), allow!
        if (src->isTypeVar() && (src->typeVarKind == TypeVarKind::Int || src->typeVarKind == TypeVarKind::Float))
        {
            if (target->isNumeric() || target->isPtr() || target->isEnum())
            {
                return target;
            }
        }
        if (!isExplicitCastValid(srcR, target))
        {
            diags_.error(DiagID::InvalidCast, e->range,
                         "invalid cast from '" + srcR->toString() + "' to '" + target->toString() + "'");
            return ctx_.types().errorTy();
        }
    }
    return target;
}

TypePtr Sema::checkCallExpr(Expr *e, TypePtr expectedType)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();

    // Special handling for generic function calls with potential type inference
    if (e->callee && e->callee->kind == ExprKind::Path && e->callee->path.size() == 1)
    {
        ValueSymbol *sym = scopes_.lookupValue(e->callee->path[0].name);
        if (sym && sym->kind == BindingKind::Function)
        {
            const FnDecl *fn = static_cast<const FnDecl *>(sym->decl);
            if (fn->isGeneric())
            {
                auto &explicitGArgs = e->callee->path[0].genericArgs;
                std::vector<TypePtr> argTVars;
                std::vector<bool> argIsConst;
                std::vector<GenericArgVal> constVals;
                std::vector<GenericArgVal> explicitVals;

                if (!explicitGArgs.empty())
                {
                    if (!resolveGenericArgsForParams(fn->genericParams, explicitGArgs, explicitVals, e->range))
                    {
                        return tc.errorTy();
                    }
                    for (size_t i = 0; i < fn->genericParams.size(); ++i)
                    {
                        argIsConst.push_back(fn->genericParams[i].isConst);
                        if (fn->genericParams[i].isConst)
                        {
                            argTVars.push_back(nullptr);
                            constVals.push_back(explicitVals[i]);
                        }
                        else
                        {
                            argTVars.push_back(explicitVals[i].typeArg);
                            constVals.push_back({});
                        }
                    }
                }
                else
                {
                    for (size_t i = 0; i < fn->genericParams.size(); ++i)
                    {
                        if (fn->genericParams[i].isConst)
                        {
                            diags_.error(DiagID::InvalidGenericArg, e->range,
                                         "const generic parameter '" + fn->genericParams[i].name +
                                             "' cannot be inferred; specify with turbofish '::<...>'");
                            return tc.errorTy();
                        }
                        argIsConst.push_back(false);
                        argTVars.push_back(tc.freshTypeVar(TypeVarKind::Any));
                        constVals.push_back({});
                    }
                }

                // Check argument count
                if (e->args.size() != fn->params.size())
                {
                    diags_.error(DiagID::WrongCallArity, e->range,
                                 "function '" + fn->name + "' expects " + std::to_string(fn->params.size()) +
                                     " argument(s), got " + std::to_string(e->args.size()));
                    return tc.errorTy();
                }

                auto substWithTVars = [&](TypePtr ty) -> TypePtr {
                    // Replace GenericParam(i) with argTVars[i]
                    std::function<TypePtr(TypePtr)> go = [&](TypePtr t) -> TypePtr {
                        if (!t)
                            return t;
                        if (t->kind == TypeKind::GenericParam && t->genericParamIndex < argTVars.size() &&
                            !argIsConst[t->genericParamIndex])
                        {
                            return argTVars[t->genericParamIndex];
                        }
                        if (t->kind == TypeKind::Ptr)
                            return tc.getPtrType(go(t->pointee), t->isConstPtr);
                        if (t->kind == TypeKind::Array)
                        {
                            if (!t->symbolicArrayLen.empty())
                            {
                                return tc.getSymbolicArrayType(go(t->elemType), t->symbolicArrayLen);
                            }
                            return tc.getArrayType(go(t->elemType), t->arrayLen);
                        }
                        if (t->kind == TypeKind::FnPtr)
                        {
                            std::vector<TypePtr> ps;
                            ps.reserve(t->paramTypes.size());
                            for (TypePtr p : t->paramTypes)
                                ps.push_back(go(p));
                            return tc.getFnPtrType(std::move(ps), go(t->returnType), t->isVariadic, t->abi);
                        }
                        if (t->kind == TypeKind::Struct && !t->genericArgs.empty())
                        {
                            std::vector<GenericArgVal> sub;
                            sub.reserve(t->genericArgs.size());
                            for (const auto &ga : t->genericArgs)
                            {
                                if (ga.isType)
                                    sub.push_back(GenericArgVal::fromType(go(ga.typeArg)));
                                else
                                    sub.push_back(ga);
                            }
                            return tc.getStructType(t->structDecl, std::move(sub));
                        }
                        if (t->kind == TypeKind::Union && !t->genericArgs.empty())
                        {
                            std::vector<GenericArgVal> sub;
                            sub.reserve(t->genericArgs.size());
                            for (const auto &ga : t->genericArgs)
                            {
                                if (ga.isType)
                                    sub.push_back(GenericArgVal::fromType(go(ga.typeArg)));
                                else
                                    sub.push_back(ga);
                            }
                            return tc.getUnionType(t->unionDecl, std::move(sub));
                        }
                        return t;
                    };
                    return go(ty);
                };

                for (size_t i = 0; i < e->args.size(); ++i)
                {
                    TypePtr pty = substWithTVars(fn->params[i].resolvedType);
                    TypePtr aty = checkExpr(e->args[i], pty);
                    if (!fc->unifier->unifyAssignable(aty, pty))
                    {
                        diags_.error(DiagID::TypeMismatch, e->args[i]->range,
                                     "argument " + std::to_string(i + 1) + " of '" + fn->name + "': expected '" +
                                         fc->unifier->resolveFinal(pty)->toString() + "', found '" +
                                         fc->unifier->resolveFinal(aty)->toString() + "'");
                    }
                    else if (aty->isPtr() && pty->isPtr() && !aty->isConstPtr && pty->isConstPtr)
                    {
                        e->args[i]->resolvedHasImplicitConstConv = true;
                    }
                }

                TypePtr retTy = substWithTVars(fn->resolvedRetType);
                if (expectedType)
                {
                    fc->unifier->unifyAssignable(retTy, expectedType);
                }

                // Queue deferred monomorphization if concrete; check explicit inference succeeded
                if (explicitGArgs.empty())
                {
                    for (size_t i = 0; i < fn->genericParams.size(); ++i)
                    {
                        if (fc->unifier->hasUnresolvedVar(argTVars[i]))
                        {
                            diags_.error(DiagID::BehavioralInferenceDisallowed, e->range,
                                         "cannot infer type parameter '" + fn->genericParams[i].name + "' of '" +
                                             fn->name +
                                             "' from arguments or return anchor; specify with turbofish '::<...>'");
                            return tc.errorTy();
                        }
                    }
                }

                e->callee->resolvedType = fn->resolvedFnType;
                e->callee->bindingKind = BindingKind::Function;
                e->callee->resolvedDecl = fn;
                fc->typedExprs.push_back(e->callee);

                // Defer final instantiation until finalizeCurrentFn resolves ?Int -> i32, etc.
                PendingGenericCall pc;
                pc.expr = e->callee;
                pc.isMethod = false;
                pc.fnTemplate = fn;
                pc.argTypeVars = argTVars;
                pc.argIsConst = argIsConst;
                pc.constArgs = constVals;
                fc->pendingCalls.push_back(std::move(pc));
                return retTy;
            }
        }
    }

    TypePtr calleeTy = checkExpr(e->callee, nullptr);
    calleeTy = fc->unifier->resolve(calleeTy);
    if (calleeTy->isError())
        return tc.errorTy();
    if (!calleeTy->isFnPtr())
    {
        diags_.error(DiagID::NotCallable, e->callee->range,
                     "expression of type '" + calleeTy->toString() + "' is not callable");
        return tc.errorTy();
    }

    size_t fixedCount = calleeTy->paramTypes.size();
    if (calleeTy->isVariadic)
    {
        if (e->args.size() < fixedCount)
        {
            diags_.error(DiagID::WrongCallArity, e->range,
                         "expected at least " + std::to_string(fixedCount) + " argument(s), got " +
                             std::to_string(e->args.size()));
        }
        e->resolvedIsVariadicCall = true;
        e->resolvedFixedParamCount = static_cast<uint32_t>(fixedCount);
    }
    else if (e->args.size() != fixedCount)
    {
        diags_.error(DiagID::WrongCallArity, e->range,
                     "expected " + std::to_string(fixedCount) + " argument(s), got " + std::to_string(e->args.size()));
    }

    for (size_t i = 0; i < e->args.size(); ++i)
    {
        TypePtr expected = (i < fixedCount) ? calleeTy->paramTypes[i] : nullptr;
        TypePtr aty = checkExpr(e->args[i], expected);
        if (expected)
        {
            if (!fc->unifier->unifyAssignable(aty, expected))
            {
                diags_.error(DiagID::TypeMismatch, e->args[i]->range,
                             "argument " + std::to_string(i + 1) + ": expected '" + expected->toString() +
                                 "', found '" + fc->unifier->resolveFinal(aty)->toString() + "'");
            }
            else if (aty->isPtr() && expected->isPtr() && !aty->isConstPtr && expected->isConstPtr)
            {
                e->args[i]->resolvedHasImplicitConstConv = true;
            }
        }
    }
    return calleeTy->returnType ? calleeTy->returnType : tc.unitTy();
}

TypePtr Sema::lookupFieldPath(TypePtr aggTy, const std::string &name, std::vector<uint32_t> &outPath,
                                bool &found) const
{
    found = false;
    outPath.clear();
    if (!aggTy || !aggTy->isAggregate() || aggTy->isOpaqueAggregate())
        return nullptr;
    const auto &fields = aggTy->isStruct() ? aggTy->structDecl->fields : aggTy->unionDecl->fields;
    const auto &params = aggTy->isStruct() ? aggTy->structDecl->genericParams : aggTy->unionDecl->genericParams;
    for (uint32_t i = 0; i < fields.size(); ++i)
    {
        if (!fields[i].isAnonymous && fields[i].name == name)
        {
            found = true;
            outPath.push_back(i);
            TypePtr fty = fields[i].resolvedType;
            if (!params.empty() && !aggTy->genericArgs.empty())
            {
                return const_cast<Sema *>(this)->substituteType(fty, params, aggTy->genericArgs);
            }
            return fty;
        }
        if (fields[i].isAnonymous)
        {
            TypePtr subTy = fields[i].resolvedType;
            if (!params.empty() && !aggTy->genericArgs.empty())
            {
                subTy = const_cast<Sema *>(this)->substituteType(subTy, params, aggTy->genericArgs);
            }
            std::vector<uint32_t> innerPath;
            bool innerFound = false;
            TypePtr leafTy = lookupFieldPath(subTy, name, innerPath, innerFound);
            if (innerFound)
            {
                found = true;
                outPath.push_back(i);
                outPath.insert(outPath.end(), innerPath.begin(), innerPath.end());
                return leafTy;
            }
        }
    }
    return nullptr;
}

TypePtr Sema::lookupFieldType(TypePtr aggTy, const std::string &name, uint32_t &outIdx, bool &found) const
{
    std::vector<uint32_t> path;
    TypePtr ty = lookupFieldPath(aggTy, name, path, found);
    outIdx = path.empty() ? 0 : path[0];
    return ty;
}

TypePtr Sema::checkMemberExpr(Expr *e)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    TypePtr baseTy = checkExpr(e->lhs, nullptr);
    baseTy = fc->unifier->resolve(baseTy);
    if (baseTy->isError())
        return tc.errorTy();

    if (baseTy->isGenericParam())
    {
        diags_.error(DiagID::GenericOpUnsupported, e->range,
                     "cannot access field '" + e->memberName + "' on unconstrained generic type '" +
                         baseTy->toString() + "'");
        return tc.errorTy();
    }

    TypePtr aggTy = baseTy;
    bool isConst = e->lhs->isConstLValue;

    if (e->isArrow)
    {
        if (!baseTy->isPtr())
        {
            diags_.error(DiagID::UseDotForValue, e->range,
                         "use '.' instead of '->' to access field '" + e->memberName + "' on non-pointer value",
                         {{e->memberRange, "." + e->memberName}});
            return tc.errorTy();
        }
        aggTy = baseTy->pointee;
        isConst = baseTy->isConstPtr;
    }
    else
    {
        if (baseTy->isPtr())
        {
            diags_.error(DiagID::UseArrowForPointer, e->range,
                         "use '->' instead of '.' to access field '" + e->memberName + "' through pointer",
                         {{e->memberRange, "->" + e->memberName}});
            return tc.errorTy();
        }
    }

    if (!aggTy->isAggregate())
    {
        diags_.error(DiagID::NotAStructOrUnion, e->range, "type '" + aggTy->toString() + "' has no fields");
        return tc.errorTy();
    }
    if (aggTy->isOpaqueAggregate())
    {
        diags_.error(DiagID::VoidValueDisallowed, e->range,
                     "cannot access field '" + e->memberName + "' of opaque type '" + aggTy->toString() + "'");
        return tc.errorTy();
    }

    std::vector<uint32_t> fpath;
    bool found = false;
    TypePtr fty = lookupFieldPath(aggTy, e->memberName, fpath, found);
    if (!found)
    {
        diags_.error(DiagID::MemberNotFound, e->memberRange,
                     "no field '" + e->memberName + "' on type '" + aggTy->toString() + "'");
        return tc.errorTy();
    }

    e->resolvedIndex = fpath[0];
    if (fpath.size() > 1)
        e->resolvedIndexPath = fpath;
    e->resolvedAggregateType = aggTy;
    e->isLValue = e->isArrow || e->lhs->isLValue;
    e->isConstLValue = isConst;

    uint64_t falign = (!e->isArrow && e->lhs->resolvedAccessAlign > 0) ? e->lhs->resolvedAccessAlign : 0;
    TypePtr curAgg = aggTy;
    for (size_t step = 0; step < fpath.size(); ++step)
    {
        auto lay = layout_.computeRecordLayout(curAgg, e->range);
        if (!lay || fpath[step] >= lay->fieldAligns.size())
            break;
        uint64_t stepAlign = std::max<uint64_t>(1, lay->fieldAligns[fpath[step]]);
        falign = (falign == 0) ? stepAlign : std::min(falign, stepAlign);
        if (step + 1 < fpath.size())
        {
            const auto &fs = curAgg->isStruct() ? curAgg->structDecl->fields : curAgg->unionDecl->fields;
            const auto &ps =
                curAgg->isStruct() ? curAgg->structDecl->genericParams : curAgg->unionDecl->genericParams;
            curAgg = substituteType(fs[fpath[step]].resolvedType, ps, curAgg->genericArgs);
        }
    }
    e->resolvedAccessAlign = falign;
    return fty;
}

TypePtr Sema::checkMethodCallExpr(Expr *e, TypePtr expectedType)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    (void)expectedType;

    TypePtr baseTy = checkExpr(e->lhs, nullptr);
    baseTy = fc->unifier->resolve(baseTy);
    if (baseTy->isError())
        return tc.errorTy();

    // Built-in pointer method `.offset(n: isize)` (explicitly used in design demo!)
    if (!e->isArrow && baseTy->isPtr() && e->memberName == "offset")
    {
        if (baseTy->pointee->isVoid())
        {
            diags_.error(
                DiagID::CannotOffsetVoidPtr, e->range,
                "cannot call '.offset(...)' on opaque '*void' pointer; cast to '*u8' or a typed pointer first");
            return tc.errorTy();
        }
        if (baseTy->pointee->isOpaqueAggregate())
        {
            diags_.error(DiagID::CannotOffsetVoidPtr, e->range,
                         "cannot call '.offset(...)' on pointer to opaque type '" + baseTy->pointee->toString() + "'");
            return tc.errorTy();
        }
        if (e->args.size() != 1)
        {
            diags_.error(DiagID::WrongCallArity, e->range, "pointer '.offset(count)' expects exactly 1 argument");
            return tc.errorTy();
        }
        TypePtr argTy = checkExpr(e->args[0], tc.isizeTy());
        if (!fc->unifier->unify(argTy, tc.isizeTy()))
        {
            diags_.error(DiagID::TypeMismatch, e->args[0]->range,
                         "'.offset' count must be 'isize', found '" + fc->unifier->resolveFinal(argTy)->toString() +
                             "'");
        }
        e->builtinMethod = BuiltinMethodKind::PtrOffset;
        return baseTy;
    }

    if (baseTy->isGenericParam())
    {
        diags_.error(DiagID::GenericOpUnsupported, e->range,
                     "cannot call method '" + e->memberName + "' on unconstrained generic type '" + baseTy->toString() +
                         "'");
        return tc.errorTy();
    }

    if (e->isArrow && !baseTy->isPtr())
    {
        diags_.error(DiagID::UseDotForValue, e->range,
                     "use '.' instead of '->' to call method '" + e->memberName + "' on a value");
        return tc.errorTy();
    }
    if (!e->isArrow && baseTy->isPtr())
    {
        diags_.error(DiagID::UseArrowForPointer, e->range,
                     "use '->' instead of '.' to call method '" + e->memberName + "' through a pointer");
        return tc.errorTy();
    }

    TypePtr structTy = e->isArrow ? baseTy->pointee : baseTy;
    auto tryFieldFnCall = [&](TypePtr aggTy) -> std::optional<TypePtr> {
        if (!aggTy || !aggTy->isAggregate() || aggTy->isOpaqueAggregate())
            return std::nullopt;
        std::vector<uint32_t> fpath;
        bool found = false;
        TypePtr fty = lookupFieldPath(aggTy, e->memberName, fpath, found);
        if (!found || !fty || !fty->isFnPtr())
            return std::nullopt;

        e->isFieldCall = true;
        e->resolvedAggregateType = aggTy;
        e->resolvedIndex = fpath[0];
        if (fpath.size() > 1)
            e->resolvedIndexPath = fpath;
        e->resolvedFieldFnType = fty;

        uint64_t falign = (!e->isArrow && e->lhs->resolvedAccessAlign > 0) ? e->lhs->resolvedAccessAlign : 0;
        TypePtr curAgg = aggTy;
        for (size_t step = 0; step < fpath.size(); ++step)
        {
            auto lay = layout_.computeRecordLayout(curAgg, e->range);
            if (!lay || fpath[step] >= lay->fieldAligns.size())
                break;
            uint64_t stepAlign = std::max<uint64_t>(1, lay->fieldAligns[fpath[step]]);
            falign = (falign == 0) ? stepAlign : std::min(falign, stepAlign);
            if (step + 1 < fpath.size())
            {
                const auto &fs = curAgg->isStruct() ? curAgg->structDecl->fields : curAgg->unionDecl->fields;
                const auto &ps =
                    curAgg->isStruct() ? curAgg->structDecl->genericParams : curAgg->unionDecl->genericParams;
                curAgg = substituteType(fs[fpath[step]].resolvedType, ps, curAgg->genericArgs);
            }
        }
        e->resolvedAccessAlign = falign;

        size_t fixedCount = fty->paramTypes.size();
        if (fty->isVariadic)
        {
            if (e->args.size() < fixedCount)
            {
                diags_.error(DiagID::WrongCallArity, e->range,
                             "expected at least " + std::to_string(fixedCount) + " argument(s), got " +
                                 std::to_string(e->args.size()));
            }
            e->resolvedIsVariadicCall = true;
            e->resolvedFixedParamCount = static_cast<uint32_t>(fixedCount);
        }
        else if (e->args.size() != fixedCount)
        {
            diags_.error(DiagID::WrongCallArity, e->range,
                         "expected " + std::to_string(fixedCount) + " argument(s), got " +
                             std::to_string(e->args.size()));
        }
        for (size_t i = 0; i < e->args.size(); ++i)
        {
            TypePtr expected = (i < fixedCount) ? fty->paramTypes[i] : nullptr;
            TypePtr aty = checkExpr(e->args[i], expected);
            if (expected)
            {
                if (!fc->unifier->unifyAssignable(aty, expected))
                {
                    diags_.error(DiagID::TypeMismatch, e->args[i]->range,
                                 "argument " + std::to_string(i + 1) + ": expected '" + expected->toString() +
                                     "', found '" + fc->unifier->resolveFinal(aty)->toString() + "'");
                }
                else if (aty->isPtr() && expected->isPtr() && !aty->isConstPtr && expected->isConstPtr)
                {
                    e->args[i]->resolvedHasImplicitConstConv = true;
                }
            }
        }
        return fty->returnType ? fty->returnType : tc.unitTy();
    };

    if (!structTy->isStruct())
    {
        if (auto res = tryFieldFnCall(structTy))
            return *res;
        diags_.error(DiagID::MemberNotFound, e->memberRange,
                     "type '" + structTy->toString() + "' does not support methods (impl is for structs only)");
        return tc.errorTy();
    }

    const StructDecl *sd = structTy->structDecl;
    const ImplBlock *impl = nullptr;
    const MethodDecl *m = findMethod(sd, e->memberName, &impl);
    if (!m)
    {
        if (auto res = tryFieldFnCall(structTy))
            return *res;
        diags_.error(DiagID::MemberNotFound, e->memberRange,
                     "no method '" + e->memberName + "' found on struct '" + sd->name + "'");
        return tc.errorTy();
    }

    if (m->receiver == ReceiverKind::None)
    {
        diags_.error(DiagID::MethodReceiverMismatch, e->memberRange,
                     "'" + sd->name + "::" + m->name + "' is an associated function without a self receiver");
        return tc.errorTy();
    }
    if (e->isArrow && m->receiver == ReceiverKind::SelfValue)
    {
        diags_.error(DiagID::MethodReceiverMismatch, e->memberRange,
                     "method '" + m->name + "' takes 'self' by value, not '*self'; dereference first or use '.'");
        return tc.errorTy();
    }
    if (!e->isArrow && m->receiver == ReceiverKind::SelfPtr)
    {
        diags_.error(DiagID::MethodReceiverMismatch, e->memberRange,
                     "method '" + m->name + "' takes '*self'; take a pointer and call with '->'");
        return tc.errorTy();
    }
    if (e->isArrow && baseTy->isConstPtr && m->receiver == ReceiverKind::SelfPtr)
    {
        diags_.error(DiagID::CannotModifyConstPtr, e->range,
                     "cannot call '*self' method '" + m->name + "' through a 'const *' pointer");
        return tc.errorTy();
    }

    // Substitute owner generic args + method generic args
    std::vector<GenericParam> allParams;
    std::vector<GenericArgVal> allArgs;
    if (impl)
        allParams = impl->genericParams;
    allArgs = structTy->genericArgs;

    std::vector<GenericArgVal> methodArgs;
    if (m->isGeneric())
    {
        if (e->genericArgs.empty())
        {
            diags_.error(DiagID::InvalidGenericArity, e->range,
                         "generic method '" + m->name + "' requires explicit turbofish '::<...>'");
            return tc.errorTy();
        }
        if (!resolveGenericArgsForParams(m->genericParams, e->genericArgs, methodArgs, e->range))
        {
            return tc.errorTy();
        }
    }
    for (const auto &gp : m->genericParams)
        allParams.push_back(gp);
    for (const auto &ma : methodArgs)
        allArgs.push_back(ma);

    if (e->args.size() != m->params.size())
    {
        diags_.error(DiagID::WrongCallArity, e->range,
                     "method '" + m->name + "' expects " + std::to_string(m->params.size()) + " argument(s), got " +
                         std::to_string(e->args.size()));
    }
    for (size_t i = 0; i < e->args.size() && i < m->params.size(); ++i)
    {
        TypePtr expected = substituteType(m->params[i].resolvedType, allParams, allArgs);
        TypePtr aty = checkExpr(e->args[i], expected);
        if (!fc->unifier->unifyAssignable(aty, expected))
        {
            diags_.error(DiagID::TypeMismatch, e->args[i]->range,
                         "argument " + std::to_string(i + 1) + " of '" + m->name + "': expected '" +
                             expected->toString() + "', found '" + fc->unifier->resolveFinal(aty)->toString() + "'");
        }
        else if (aty->isPtr() && expected->isPtr() && !aty->isConstPtr && expected->isConstPtr)
        {
            e->args[i]->resolvedHasImplicitConstConv = true;
        }
    }

    e->resolvedDecl = m;
    e->resolvedAggregateType = structTy;
    bool needsInst = sd->isGeneric() || (impl && !impl->genericParams.empty()) || m->isGeneric();
    bool hasUnresolved = structTy->containsGenericOrUnresolved();
    for (const auto &ma : methodArgs)
    {
        if (ma.isType && ma.typeArg && ma.typeArg->containsGenericOrUnresolved())
            hasUnresolved = true;
    }
    if (needsInst && !fc->isGenericBody && !hasUnresolved)
    {
        if (MethodDecl *inst = instantiateMethod(m, structTy, structTy->genericArgs, methodArgs, e->range))
        {
            e->resolvedCalleeSymbol = inst->symbolName;
            e->resolvedMethodInst = inst;
        }
    }
    else if (!needsInst)
    {
        e->resolvedCalleeSymbol = m->symbolName;
    }
    return substituteType(m->resolvedRetType, allParams, allArgs);
}

TypePtr Sema::checkIndexExpr(Expr *e)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    TypePtr baseTy = checkExpr(e->lhs, nullptr);
    TypePtr idxTy = checkExpr(e->rhs, tc.usizeTy());
    baseTy = fc->unifier->resolve(baseTy);
    if (baseTy->isError())
        return tc.errorTy();

    if (!isIntOrIntVar(idxTy, *fc->unifier))
    {
        diags_.error(DiagID::TypeMismatch, e->rhs->range, "array/pointer index must be an integer");
    }

    if (baseTy->isArray())
    {
        // Constant indices into a named array are checked now. Array members are left alone because
        // C headers commonly over-index a trailing array.
        const Expr *base = e->lhs;
        while (base->kind == ExprKind::Paren)
            base = base->lhs;
        const Expr *index = e->rhs;
        while (index->kind == ExprKind::Paren)
            index = index->lhs;
        bool negative = index->kind == ExprKind::Unary && index->op == TokenKind::Minus;
        if (negative)
            index = index->lhs;
        if (base->kind == ExprKind::Path && index->kind == ExprKind::IntLit)
        {
            KrustU128 limit = baseTy->arrayLen;
            if (addressOfOperand_ == e)
                limit += 1; // one past the end
            if ((negative && index->intVal != 0) || index->intVal >= limit)
            {
                diags_.error(DiagID::ConstIndexOutOfBounds, e->rhs->range,
                             "index is out of bounds for '" + baseTy->toString() + "'");
            }
        }
        e->isLValue = e->lhs->isLValue;
        e->isConstLValue = e->lhs->isConstLValue;
        if (e->lhs->resolvedAccessAlign > 0)
        {
            e->resolvedAccessAlign = std::min(e->lhs->resolvedAccessAlign, layout_.alignOf(baseTy->elemType, e->range));
        }
        return baseTy->elemType;
    }
    if (baseTy->isPtr())
    {
        if (baseTy->pointee->isVoid())
        {
            diags_.error(DiagID::VoidValueDisallowed, e->range, "cannot index into '*void'");
            return tc.errorTy();
        }
        if (baseTy->pointee->isOpaqueAggregate())
        {
            diags_.error(DiagID::VoidValueDisallowed, e->range,
                         "cannot index into pointer to opaque type '" + baseTy->pointee->toString() + "'");
            return tc.errorTy();
        }
        e->isLValue = true;
        e->isConstLValue = baseTy->isConstPtr;
        return baseTy->pointee;
    }
    diags_.error(DiagID::InvalidIndexTarget, e->lhs->range, "cannot index into type '" + baseTy->toString() + "'");
    return tc.errorTy();
}

bool Sema::initsShareOneUnionMember(TypePtr unionTy, const Expr *e)
{
    std::vector<std::vector<uint32_t>> paths;
    for (const auto &fi : e->fieldInits)
    {
        std::vector<uint32_t> path;
        bool found = false;
        lookupFieldPath(unionTy, fi.name, path, found);
        if (!found || path.size() < 2)
            return false;
        paths.push_back(std::move(path));
    }
    // Any two fields must part ways inside a struct: union members would overwrite each other.
    for (size_t i = 0; i < paths.size(); ++i)
    {
        for (size_t j = i + 1; j < paths.size(); ++j)
        {
            TypePtr cur = unionTy;
            size_t step = 0;
            while (step < paths[i].size() && step < paths[j].size() && paths[i][step] == paths[j][step])
            {
                const auto &fields = cur->isStruct() ? cur->structDecl->fields : cur->unionDecl->fields;
                const auto &params =
                    cur->isStruct() ? cur->structDecl->genericParams : cur->unionDecl->genericParams;
                cur = substituteType(fields[paths[i][step]].resolvedType, params, cur->genericArgs);
                ++step;
            }
            if (step >= paths[i].size() || step >= paths[j].size() || !cur->isStruct())
                return false;
        }
    }
    return !paths.empty();
}

TypePtr Sema::checkStructInitExpr(Expr *e, TypePtr expectedType)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    (void)expectedType;
    if (e->path.size() != 1)
    {
        diags_.error(DiagID::UndefinedType, e->range, "invalid struct/union initializer path");
        return tc.errorTy();
    }
    const std::string &name = e->path[0].name;
    TypePtr aggTy = resolveStructOrUnionType(name, e->path[0].genericArgs, e->range);
    if (!aggTy || aggTy->isError())
    {
        if (!aggTy)
            diags_.error(DiagID::UndefinedType, e->range, "unknown struct or union '" + name + "'");
        return tc.errorTy();
    }
    if (aggTy->isOpaqueAggregate())
    {
        diags_.error(DiagID::VoidValueDisallowed, e->range,
                     "cannot initialize opaque type '" + aggTy->toString() + "'");
        return tc.errorTy();
    }
    e->resolvedAggregateType = aggTy;

    if (aggTy->isUnion())
    {
        if (e->fieldInits.size() != 1)
        {
            // Several initializers are fine when they are different fields of one anonymous struct.
            if (!initsShareOneUnionMember(aggTy, e))
            {
                diags_.error(DiagID::UnionInitRequiresOneField, e->range,
                             "union '" + name + "' initializer must specify exactly one field");
                return aggTy;
            }
            for (auto &fi : e->fieldInits)
            {
                std::vector<uint32_t> path;
                bool ok = false;
                TypePtr ft = lookupFieldPath(aggTy, fi.name, path, ok);
                fi.resolvedFieldIdx = path[0];
                fi.resolvedFieldPath = path;
                TypePtr vty = checkExpr(fi.value, ft);
                if (!fc->unifier->unifyAssignable(vty, ft))
                {
                    diags_.error(DiagID::TypeMismatch, fi.value->range,
                                 "field '" + fi.name + "': expected '" + ft->toString() + "', found '" +
                                     fc->unifier->resolveFinal(vty)->toString() + "'");
                }
                else if (vty->isPtr() && ft->isPtr() && !vty->isConstPtr && ft->isConstPtr)
                {
                    fi.value->resolvedHasImplicitConstConv = true;
                }
            }
            return aggTy;
        }
        std::vector<uint32_t> fpath;
        bool found = false;
        TypePtr fty = lookupFieldPath(aggTy, e->fieldInits[0].name, fpath, found);
        if (!found)
        {
            diags_.error(DiagID::UnknownStructField, e->fieldInits[0].range,
                         "union '" + name + "' has no field '" + e->fieldInits[0].name + "'");
            return aggTy;
        }
        e->fieldInits[0].resolvedFieldIdx = fpath[0];
        if (fpath.size() > 1)
            e->fieldInits[0].resolvedFieldPath = fpath;
        TypePtr vt = checkExpr(e->fieldInits[0].value, fty);
        if (!fc->unifier->unifyAssignable(vt, fty))
        {
            diags_.error(DiagID::TypeMismatch, e->fieldInits[0].value->range,
                         "field '" + e->fieldInits[0].name + "': expected '" + fty->toString() + "', found '" +
                             fc->unifier->resolveFinal(vt)->toString() + "'");
        }
        else if (vt->isPtr() && fty->isPtr() && !vt->isConstPtr && fty->isConstPtr)
        {
            e->fieldInits[0].value->resolvedHasImplicitConstConv = true;
        }
        return aggTy;
    }

    // Struct (including flattened anonymous nested struct/union fields)
    std::vector<std::vector<uint32_t>> filledPaths;
    auto pathEquals = [](const std::vector<uint32_t> &a, const std::vector<uint32_t> &b) { return a == b; };
    auto isPrefixUnionConflict = [&](const std::vector<uint32_t> &a, const std::vector<uint32_t> &b) -> bool {
        size_t n = std::min(a.size(), b.size());
        TypePtr cur = aggTy;
        for (size_t depth = 0; depth < n; ++depth)
        {
            if (cur->isUnion() && a[depth] != b[depth])
                return true;
            if (a[depth] != b[depth])
                return false;
            const auto &fs = cur->isStruct() ? cur->structDecl->fields : cur->unionDecl->fields;
            const auto &ps = cur->isStruct() ? cur->structDecl->genericParams : cur->unionDecl->genericParams;
            if (a[depth] >= fs.size() || !fs[a[depth]].isAnonymous)
                return false;
            cur = substituteType(fs[a[depth]].resolvedType, ps, cur->genericArgs);
        }
        return false;
    };

    for (auto &fi : e->fieldInits)
    {
        std::vector<uint32_t> fpath;
        bool found = false;
        TypePtr fty = lookupFieldPath(aggTy, fi.name, fpath, found);
        if (!found)
        {
            diags_.error(DiagID::UnknownStructField, fi.range, "struct '" + name + "' has no field '" + fi.name + "'");
            continue;
        }
        bool dup = false;
        bool unionConflict = false;
        for (const auto &prev : filledPaths)
        {
            if (pathEquals(prev, fpath))
            {
                dup = true;
                break;
            }
            if (isPrefixUnionConflict(prev, fpath))
            {
                unionConflict = true;
                break;
            }
        }
        if (dup)
        {
            diags_.error(DiagID::DuplicateField, fi.range, "field '" + fi.name + "' specified more than once");
        }
        else if (unionConflict)
        {
            diags_.error(DiagID::UnionInitRequiresOneField, fi.range,
                         "anonymous union inside '" + name + "' cannot initialize more than one variant");
        }
        filledPaths.push_back(fpath);
        fi.resolvedFieldIdx = fpath[0];
        if (fpath.size() > 1)
            fi.resolvedFieldPath = fpath;
        TypePtr vt = checkExpr(fi.value, fty);
        if (!fc->unifier->unifyAssignable(vt, fty))
        {
            diags_.error(DiagID::TypeMismatch, fi.value->range,
                         "field '" + fi.name + "': expected '" + fty->toString() + "', found '" +
                             fc->unifier->resolveFinal(vt)->toString() + "'");
        }
        else if (vt->isPtr() && fty->isPtr() && !vt->isConstPtr && fty->isConstPtr)
        {
            fi.value->resolvedHasImplicitConstConv = true;
        }
    }

    auto hasAnyWithPrefix = [&](const std::vector<uint32_t> &prefix) -> bool {
        for (const auto &fp : filledPaths)
        {
            if (fp.size() < prefix.size())
                continue;
            bool ok = true;
            for (size_t k = 0; k < prefix.size(); ++k)
            {
                if (fp[k] != prefix[k])
                {
                    ok = false;
                    break;
                }
            }
            if (ok)
                return true;
        }
        return false;
    };

    std::function<void(TypePtr, std::vector<uint32_t> &)> verifyComplete =
        [&](TypePtr cur, std::vector<uint32_t> &prefix) {
            if (!cur || !cur->isAggregate())
                return;
            const auto &fs = cur->isStruct() ? cur->structDecl->fields : cur->unionDecl->fields;
            const auto &ps = cur->isStruct() ? cur->structDecl->genericParams : cur->unionDecl->genericParams;
            if (cur->isUnion())
            {
                bool any = false;
                for (uint32_t i = 0; i < fs.size(); ++i)
                {
                    prefix.push_back(i);
                    if (hasAnyWithPrefix(prefix))
                    {
                        any = true;
                        if (fs[i].isAnonymous)
                        {
                            verifyComplete(substituteType(fs[i].resolvedType, ps, cur->genericArgs), prefix);
                        }
                    }
                    prefix.pop_back();
                }
                if (!any)
                {
                    diags_.error(DiagID::MissingStructField, e->range,
                                 "missing initializer for anonymous union in struct '" + name + "'");
                }
                return;
            }
            for (uint32_t i = 0; i < fs.size(); ++i)
            {
                prefix.push_back(i);
                if (fs[i].isAnonymous)
                {
                    verifyComplete(substituteType(fs[i].resolvedType, ps, cur->genericArgs), prefix);
                }
                else if (!hasAnyWithPrefix(prefix))
                {
                    diags_.error(DiagID::MissingStructField, e->range,
                                 "missing field '" + fs[i].name + "' in initializer for struct '" + name + "'");
                }
                prefix.pop_back();
            }
        };

    std::vector<uint32_t> rootPrefix;
    verifyComplete(aggTy, rootPrefix);
    return aggTy;
}

TypePtr Sema::checkArrayInitExpr(Expr *e, TypePtr expectedType)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    TypePtr elemExpected = nullptr;
    if (expectedType)
    {
        TypePtr exp = fc->unifier->resolve(expectedType);
        if (exp && exp->isArray())
            elemExpected = exp->elemType;
    }
    if (e->elements.empty())
    {
        diags_.error(DiagID::ArrayLengthNegativeOrZero, e->range, "empty array literal is not allowed");
        return tc.errorTy();
    }
    TypePtr elemTy = elemExpected ? elemExpected : tc.freshTypeVar(TypeVarKind::Any);
    for (Expr *el : e->elements)
    {
        TypePtr t = checkExpr(el, elemTy);
        if (!fc->unifier->unifyAssignable(t, elemTy))
        {
            diags_.error(DiagID::TypeMismatch, el->range,
                         "array element type mismatch: expected '" + fc->unifier->resolveFinal(elemTy)->toString() +
                             "', found '" + fc->unifier->resolveFinal(t)->toString() + "'");
        }
    }
    return tc.getArrayType(fc->unifier->resolve(elemTy), e->elements.size());
}

TypePtr Sema::checkArrayRepeatExpr(Expr *e, TypePtr expectedType)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    TypePtr elemExpected = nullptr;
    if (expectedType)
    {
        TypePtr exp = fc->unifier->resolve(expectedType);
        if (exp && exp->isArray())
            elemExpected = exp->elemType;
    }
    TypePtr elemTy = checkExpr(e->lhs, elemExpected);
    if (elemExpected && !fc->unifier->unifyAssignable(elemTy, elemExpected))
    {
        diags_.error(DiagID::TypeMismatch, e->lhs->range,
                     "array repeat element mismatch: expected '" + elemExpected->toString() + "', found '" +
                         fc->unifier->resolveFinal(elemTy)->toString() + "'");
    }
    ConstEvaluator ev(tc, layout_, diags_, scopes_, [this](TypeExpr *te) { return resolveTypeExpr(te); });
    auto countVal = ev.eval(e->repeatCount, tc.usizeTy());
    if (!countVal || countVal->kind != ConstValue::Kind::Int || countVal->asSigned() <= 0)
    {
        diags_.error(DiagID::ArrayLengthNegativeOrZero, e->repeatCount->range,
                     "array repeat count must be a positive constant integer");
        return tc.errorTy();
    }
    uint64_t n = static_cast<uint64_t>(countVal->intBits);
    e->resolvedConstOffset = n;
    return tc.getArrayType(elemExpected ? elemExpected : fc->unifier->resolve(elemTy), n);
}

TypePtr Sema::checkSizeOrAlignOfExpr(Expr *e)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    TypePtr q = nullptr;

    if (e->queryIsType)
    {
        q = resolveTypeExpr(e->queryType);
    }
    else if (e->queryType && e->queryExpr && e->queryExpr->kind == ExprKind::Path && e->queryExpr->path.size() == 1)
    {
        // Ambiguous single identifier: prefer Value (local/static) if present, else Type
        const std::string &name = e->queryExpr->path[0].name;
        if (auto *vs = scopes_.lookupValue(name))
        {
            if (vs->kind == BindingKind::Local || vs->kind == BindingKind::Param || vs->kind == BindingKind::Static ||
                vs->kind == BindingKind::Const)
            {
                q = checkExpr(e->queryExpr, nullptr);
            }
        }
        if (!q)
        {
            if (scopes_.lookupType(name) || tc.lookupPrimitive(name) || activeTypeSubs_.count(name))
            {
                q = resolveTypeExpr(e->queryType);
            }
            else
            {
                q = checkExpr(e->queryExpr, nullptr);
            }
        }
    }
    else if (e->queryExpr)
    {
        q = checkExpr(e->queryExpr, nullptr);
    }

    q = fc->unifier->resolveFinal(q);
    if (q && q->isVoid())
    {
        diags_.error(DiagID::VoidValueDisallowed, e->range, "cannot compute size or alignment of 'void'");
    }
    else if (q && q->isOpaqueAggregate())
    {
        diags_.error(DiagID::VoidValueDisallowed, e->range,
                     "cannot compute size or alignment of opaque type '" + q->toString() + "'");
    }
    e->resolvedAggregateType = q;
    if (q && !q->isError() && !q->containsGenericOrUnresolved() && !q->containsTypeVar() && !q->isOpaqueAggregate())
    {
        e->resolvedConstOffset =
            (e->kind == ExprKind::SizeOf) ? layout_.sizeOf(q, e->range) : layout_.alignOf(q, e->range);
    }
    return tc.usizeTy();
}

TypePtr Sema::checkOffsetOfExpr(Expr *e)
{
    auto &tc = ctx_.types();
    TypePtr q = resolveTypeExpr(e->queryType);
    e->resolvedAggregateType = q;
    if (!q || !q->isAggregate())
    {
        diags_.error(DiagID::InvalidOffsetOf, e->range, "offsetof requires a struct or union type");
        return tc.usizeTy();
    }
    if (q->isOpaqueAggregate())
    {
        diags_.error(DiagID::InvalidOffsetOf, e->range,
                     "cannot compute offsetof on opaque type '" + q->toString() + "'");
        return tc.usizeTy();
    }
    uint64_t off = 0;
    if (!layout_.findFieldOffset(q, e->offsetofField, off, e->range))
    {
        diags_.error(DiagID::MemberNotFound, e->memberRange,
                     "field '" + e->offsetofField + "' not found in '" + q->toString() + "'");
        return tc.usizeTy();
    }
    e->resolvedConstOffset = off;
    return tc.usizeTy();
}

TypePtr Sema::checkVaIntrinsicExpr(Expr *e)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    TypePtr vaListPtrTy = tc.getPtrType(tc.vaListTy(), false);

    switch (e->kind)
    {
    case ExprKind::VaStart: {
        if (!fc->isVariadic)
        {
            diags_.error(DiagID::InvalidVaIntrinsic, e->range,
                         "'va_start' can only be used inside a variadic function");
        }
        TypePtr apTy = checkExpr(e->lhs, vaListPtrTy);
        if (!fc->unifier->unify(apTy, vaListPtrTy))
        {
            diags_.error(DiagID::ExpectedMutablePtr, e->lhs->range,
                         "'va_start' first argument must have type '*va_list'");
        }
        checkExpr(e->rhs, nullptr);
        if (e->rhs && e->rhs->kind == ExprKind::Path && e->rhs->path.size() == 1 && !fc->lastFixedParamName.empty() &&
            e->rhs->path[0].name != fc->lastFixedParamName)
        {
            diags_.error(DiagID::InvalidVaIntrinsic, e->rhs->range,
                         "'va_start' second argument should be the last fixed parameter '" + fc->lastFixedParamName +
                             "'");
        }
        return tc.unitTy();
    }
    case ExprKind::VaCopy: {
        TypePtr dstTy = checkExpr(e->lhs, vaListPtrTy);
        TypePtr srcTy = checkExpr(e->rhs, tc.getPtrType(tc.vaListTy(), true));
        if (!fc->unifier->unify(dstTy, vaListPtrTy))
        {
            diags_.error(DiagID::ExpectedMutablePtr, e->lhs->range, "'va_copy' destination must have type '*va_list'");
        }
        if (!fc->unifier->unifyAssignable(srcTy, tc.getPtrType(tc.vaListTy(), true)))
        {
            diags_.error(DiagID::TypeMismatch, e->rhs->range,
                         "'va_copy' source must have type '*va_list' or 'const *va_list'");
        }
        return tc.unitTy();
    }
    case ExprKind::VaEnd: {
        TypePtr apTy = checkExpr(e->lhs, vaListPtrTy);
        if (!fc->unifier->unify(apTy, vaListPtrTy))
        {
            diags_.error(DiagID::ExpectedMutablePtr, e->lhs->range, "'va_end' argument must have type '*va_list'");
        }
        return tc.unitTy();
    }
    case ExprKind::VaArg: {
        TypePtr apTy = checkExpr(e->lhs, vaListPtrTy);
        if (!fc->unifier->unify(apTy, vaListPtrTy))
        {
            diags_.error(DiagID::ExpectedMutablePtr, e->lhs->range, "'va_arg' argument must have type '*va_list'");
        }
        if (e->genericArgs.size() != 1 || e->genericArgs[0].isConst || !e->genericArgs[0].typeArg)
        {
            diags_.error(DiagID::InvalidVaIntrinsic, e->range, "va_arg requires exactly one type argument");
            return tc.errorTy();
        }
        TypePtr target = resolveTypeExpr(e->genericArgs[0].typeArg);
        checkNoVoidValue(target, e->genericArgs[0].range, "va_arg type");
        if (isPromotedVarArgType(target))
        {
            diags_.warn(DiagID::VaArgTypePromotedWarning, e->range,
                        "type '" + target->toString() +
                            "' is subject to C default argument promotion in variadic calls; use 'i32' or 'f64'");
        }
        e->resolvedAggregateType = target;
        return target;
    }
    default:
        return tc.errorTy();
    }
}

TypePtr Sema::checkIfExpr(Expr *e, TypePtr expectedType)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    TypePtr condTy = checkExpr(e->cond, tc.boolTy());
    if (!fc->unifier->unify(condTy, tc.boolTy()))
    {
        diags_.error(DiagID::TypeMismatch, e->cond->range,
                     "'if' condition must be 'bool', found '" + fc->unifier->resolveFinal(condTy)->toString() + "'");
    }
    TypePtr thenTy = checkBlock(e->thenBranch, expectedType, true);
    if (!e->elseBranch)
    {
        return tc.unitTy();
    }
    TypePtr elseTy = (e->elseBranch->kind == ExprKind::If)
                         ? checkIfExpr(e->elseBranch, expectedType ? expectedType : thenTy)
                         : checkBlock(e->elseBranch, expectedType ? expectedType : thenTy, true);
    if (!fc->unifier->unify(thenTy, elseTy))
    {
        // Allow mismatch when one branch ends with explicit return / break / continue (diverging)
        if (exprDiverges(e->thenBranch))
            return elseTy;
        if (exprDiverges(e->elseBranch))
            return thenTy;
        if (expectedType && expectedType->isUnit())
            return tc.unitTy();
        diags_.error(DiagID::TypeMismatch, e->range,
                     "'if' and 'else' branches have incompatible types: '" +
                         fc->unifier->resolveFinal(thenTy)->toString() + "' and '" +
                         fc->unifier->resolveFinal(elseTy)->toString() + "'");
        return tc.errorTy();
    }
    return fc->unifier->resolve(thenTy);
}

TypePtr Sema::checkWhileExpr(Expr *e)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    TypePtr condTy = checkExpr(e->cond, tc.boolTy());
    if (!fc->unifier->unify(condTy, tc.boolTy()))
    {
        diags_.error(DiagID::TypeMismatch, e->cond->range,
                     "'while' condition must be 'bool', found '" + fc->unifier->resolveFinal(condTy)->toString() + "'");
    }
    fc->loopDepth++;
    fc->loopBreakTypes.push_back(tc.unitTy());
    checkBlock(e->thenBranch, tc.unitTy(), true);
    fc->loopBreakTypes.pop_back();
    fc->loopDepth--;
    return tc.unitTy();
}

TypePtr Sema::checkLoopExpr(Expr *e)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    TypePtr breakTy = tc.freshTypeVar(TypeVarKind::Any);
    fc->loopDepth++;
    fc->loopBreakTypes.push_back(breakTy);
    checkBlock(e->thenBranch, tc.unitTy(), true);
    fc->loopBreakTypes.pop_back();
    fc->loopDepth--;
    TypePtr resolved = fc->unifier->resolve(breakTy);
    return resolved->isTypeVar() && resolved->typeVarKind == TypeVarKind::Any ? tc.unitTy() : resolved;
}

void Sema::checkMatchPattern(Pattern *pat, TypePtr scrutTy)
{
    if (!pat)
        return;
    auto *fc = curFn();
    switch (pat->kind)
    {
    case PatternKind::Wildcard:
        return;
    case PatternKind::Or:
        for (Pattern *alt : pat->alternatives)
            checkMatchPattern(alt, scrutTy);
        return;
    case PatternKind::Bool:
        if (!fc->unifier->unify(scrutTy, ctx_.types().boolTy()))
        {
            diags_.error(DiagID::InvalidMatchPattern, pat->range,
                         "boolean pattern does not match scrutinee type '" + scrutTy->toString() + "'");
        }
        return;
    case PatternKind::Byte:
    case PatternKind::ByteRange:
        if (!isIntOrIntVar(scrutTy, *fc->unifier))
        {
            diags_.error(DiagID::InvalidMatchPattern, pat->range, "byte pattern requires integer scrutinee type");
        }
        else if (pat->intStart > pat->intEnd || (!pat->isInclusive && pat->intStart == pat->intEnd))
        {
            diags_.warn(DiagID::UnreachablePatternWarning, pat->range, "empty range pattern will never match");
        }
        return;
    case PatternKind::Int:
        if (!isIntOrIntVar(scrutTy, *fc->unifier))
        {
            diags_.error(DiagID::InvalidMatchPattern, pat->range,
                         "integer pattern does not match scrutinee type '" + scrutTy->toString() + "'");
        }
        return;
    case PatternKind::IntRange:
        if (!isIntOrIntVar(scrutTy, *fc->unifier))
        {
            diags_.error(DiagID::InvalidMatchPattern, pat->range,
                         "integer pattern does not match scrutinee type '" + scrutTy->toString() + "'");
        }
        else if (pat->intStart > pat->intEnd || (!pat->isInclusive && pat->intStart == pat->intEnd))
        {
            diags_.warn(DiagID::UnreachablePatternWarning, pat->range, "empty range pattern will never match");
        }
        return;
    case PatternKind::EnumPath: {
        auto it = enums_.find(pat->enumName);
        if (it == enums_.end())
        {
            diags_.error(DiagID::UndefinedType, pat->range, "unknown enum '" + pat->enumName + "' in match pattern");
            return;
        }
        const EnumDecl *ed = it->second;
        TypePtr ety = ctx_.types().getEnumType(ed);
        if (!fc->unifier->unify(scrutTy, ety))
        {
            diags_.error(DiagID::InvalidMatchPattern, pat->range,
                         "pattern enum '" + pat->enumName + "' does not match scrutinee type '" + scrutTy->toString() +
                             "'");
            return;
        }
        for (uint32_t i = 0; i < ed->variants.size(); ++i)
        {
            if (ed->variants[i].name == pat->variantName)
            {
                pat->resolvedEnum = ed;
                pat->resolvedVariantIndex = i;
                pat->resolvedDiscriminant = ed->variants[i].resolvedValue;
                return;
            }
        }
        diags_.error(DiagID::MemberNotFound, pat->range,
                     "enum '" + pat->enumName + "' has no variant '" + pat->variantName + "'");
        return;
    }
    }
}

void Sema::checkMatchExhaustiveness(const Expr *matchExpr, TypePtr scrutTy)
{
    bool hasWildcard = false;
    bool hasTrue = false, hasFalse = false;
    std::set<uint32_t> coveredVariants;

    std::function<void(const Pattern *)> collect = [&](const Pattern *p) {
        if (!p)
            return;
        if (p->kind == PatternKind::Wildcard)
            hasWildcard = true;
        else if (p->kind == PatternKind::Bool)
        {
            if (p->boolVal)
                hasTrue = true;
            else
                hasFalse = true;
        }
        else if (p->kind == PatternKind::EnumPath && p->resolvedEnum)
        {
            if (!coveredVariants.insert(p->resolvedVariantIndex).second)
            {
                diags_.error(DiagID::DuplicateMatchArm, p->range,
                             "duplicate match arm for enum variant '" + p->enumName + "::" + p->variantName + "'");
            }
        }
        else if (p->kind == PatternKind::Or)
        {
            for (const Pattern *alt : p->alternatives)
                collect(alt);
        }
    };

    for (const auto &arm : matchExpr->arms)
    {
        if (hasWildcard)
        {
            diags_.warn(DiagID::UnreachablePatternWarning, arm.range, "unreachable match arm after wildcard '_'");
            continue;
        }
        collect(arm.pattern);
    }
    if (hasWildcard || !scrutTy || scrutTy->isError())
        return;

    if (scrutTy->isBool())
    {
        if (!hasTrue || !hasFalse)
        {
            diags_.error(DiagID::NonExhaustiveMatch, matchExpr->range,
                         "non-exhaustive match on 'bool'; cover both 'true' and 'false' or add '_'");
        }
    }
    else if (scrutTy->isEnum() && scrutTy->enumDecl)
    {
        if (coveredVariants.size() < scrutTy->enumDecl->variants.size())
        {
            diags_.error(DiagID::NonExhaustiveMatch, matchExpr->range,
                         "non-exhaustive match on enum '" + scrutTy->enumDecl->name +
                             "'; add missing variants or wildcard '_'");
        }
    }
    else if (isIntOrIntVar(scrutTy, *curFn()->unifier))
    {
        diags_.error(DiagID::NonExhaustiveMatch, matchExpr->range,
                     "non-exhaustive match on integer type '" + scrutTy->toString() + "'; add a wildcard '_' arm");
    }
}

TypePtr Sema::checkMatchExpr(Expr *e, TypePtr expectedType)
{
    auto &tc = ctx_.types();
    auto *fc = curFn();
    TypePtr scrutTy = checkExpr(e->scrutinee, nullptr);
    scrutTy = fc->unifier->resolve(scrutTy);
    if (!scrutTy->isError() && !scrutTy->isBool() && !scrutTy->isEnum() && !isIntOrIntVar(scrutTy, *fc->unifier))
    {
        diags_.error(DiagID::TypeMismatch, e->scrutinee->range,
                     "match scrutinee must be integer, bool, or enum, found '" + scrutTy->toString() + "'");
    }

    TypePtr resultTy = expectedType ? expectedType : tc.freshTypeVar(TypeVarKind::Any);
    bool anyArm = false;
    for (auto &arm : e->arms)
    {
        checkMatchPattern(arm.pattern, scrutTy);
        TypePtr armTy = checkExpr(arm.body, expectedType ? expectedType : (anyArm ? resultTy : nullptr));
        anyArm = true;
        if (!exprDiverges(arm.body) && !fc->unifier->unifyAssignable(armTy, resultTy))
        {
            diags_.error(DiagID::TypeMismatch, arm.body->range,
                         "match arm type mismatch: expected '" + fc->unifier->resolveFinal(resultTy)->toString() +
                             "', found '" + fc->unifier->resolveFinal(armTy)->toString() + "'");
        }
    }
    checkMatchExhaustiveness(e, fc->unifier->resolve(scrutTy));
    TypePtr finalRes = fc->unifier->resolve(resultTy);
    return (finalRes->isTypeVar() && finalRes->typeVarKind == TypeVarKind::Any) ? tc.unitTy() : finalRes;
}

} // namespace krust
