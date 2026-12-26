#include "krust/AST/Type.h"
#include "krust/AST/AST.h"
#include "krust/AST/ASTContext.h"
#include "krust/Basic/TargetInfo.h"

#include <algorithm>
#include <cstdint>

namespace krust
{

namespace
{

void appendHexU64(std::string &out, uint64_t v)
{
    static constexpr char kHex[] = "0123456789abcdef";
    char buf[16];
    int len = 0;
    if (v == 0)
    {
        out.push_back('0');
        return;
    }
    while (v > 0)
    {
        buf[len++] = kHex[v & 0xf];
        v >>= 4;
    }
    while (len > 0)
        out.push_back(buf[--len]);
}

void appendPtrKey(std::string &out, const void *ptr)
{
    appendHexU64(out, static_cast<uint64_t>(reinterpret_cast<uintptr_t>(ptr)));
}

void appendU128Hex(std::string &out, KrustU128 v)
{
    uint64_t hi = static_cast<uint64_t>(v >> 64);
    uint64_t lo = static_cast<uint64_t>(v);
    if (hi != 0)
    {
        appendHexU64(out, hi);
        out.push_back('_');
    }
    appendHexU64(out, lo);
}

std::string u128ToString(KrustU128 v)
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

bool Type::isOpaqueAggregate() const
{
    return (kind == TypeKind::Struct && structDecl && structDecl->isOpaque) ||
           (kind == TypeKind::Union && unionDecl && unionDecl->isOpaque);
}

bool Type::containsGenericOrUnresolved() const
{
    switch (kind)
    {
    case TypeKind::GenericParam:
        return true;
    case TypeKind::Ptr:
        return pointee && pointee->containsGenericOrUnresolved();
    case TypeKind::Array:
        return !symbolicArrayLen.empty() || (elemType && elemType->containsGenericOrUnresolved());
    case TypeKind::FnPtr:
        if (returnType && returnType->containsGenericOrUnresolved())
            return true;
        for (TypePtr p : paramTypes)
        {
            if (p && p->containsGenericOrUnresolved())
                return true;
        }
        return false;
    case TypeKind::Struct:
    case TypeKind::Union:
        for (const auto &a : genericArgs)
        {
            if (a.isType && a.typeArg && a.typeArg->containsGenericOrUnresolved())
                return true;
        }
        return false;
    default:
        return false;
    }
}

bool Type::containsTypeVar() const
{
    switch (kind)
    {
    case TypeKind::TypeVar:
        return true;
    case TypeKind::Ptr:
        return pointee && pointee->containsTypeVar();
    case TypeKind::Array:
        return elemType && elemType->containsTypeVar();
    case TypeKind::FnPtr:
        if (returnType && returnType->containsTypeVar())
            return true;
        for (TypePtr p : paramTypes)
        {
            if (p && p->containsTypeVar())
                return true;
        }
        return false;
    case TypeKind::Struct:
    case TypeKind::Union:
        for (const auto &a : genericArgs)
        {
            if (a.isType && a.typeArg && a.typeArg->containsTypeVar())
                return true;
        }
        return false;
    default:
        return false;
    }
}

std::string Type::toString() const
{
    switch (kind)
    {
    case TypeKind::Error:
        return "<error>";
    case TypeKind::Unit:
        return "()";
    case TypeKind::Void:
        return "void";
    case TypeKind::Bool:
        return "bool";
    case TypeKind::VaList:
        return "va_list";
    case TypeKind::Int:
        if (isPtrSized)
            return isSigned ? "isize" : "usize";
        return (isSigned ? "i" : "u") + std::to_string(bitWidth);
    case TypeKind::Float:
        return "f" + std::to_string(bitWidth);
    case TypeKind::Ptr:
        return (isConstPtr ? "const *" : "*") + (pointee ? pointee->toString() : "<null>");
    case TypeKind::Array: {
        std::string len = !symbolicArrayLen.empty() ? symbolicArrayLen : std::to_string(arrayLen);
        return "[" + (elemType ? elemType->toString() : "<null>") + "; " + len + "]";
    }
    case TypeKind::FnPtr: {
        std::string s = (abi == AbiKind::C ? "extern \"C\" fn(" : "fn(");
        for (size_t i = 0; i < paramTypes.size(); ++i)
        {
            if (i > 0)
                s += ", ";
            s += paramTypes[i]->toString();
        }
        if (isVariadic)
        {
            if (!paramTypes.empty())
                s += ", ";
            s += "...";
        }
        s += ")";
        if (returnType && !returnType->isUnit())
        {
            s += " -> " + returnType->toString();
        }
        return s;
    }
    case TypeKind::Struct:
    case TypeKind::Union: {
        std::string s = nominalName;
        if (!genericArgs.empty())
        {
            s += "<";
            for (size_t i = 0; i < genericArgs.size(); ++i)
            {
                if (i > 0)
                    s += ", ";
                if (genericArgs[i].isType)
                {
                    s += genericArgs[i].typeArg ? genericArgs[i].typeArg->toString() : "<null>";
                }
                else
                {
                    s += u128ToString(genericArgs[i].constArg.bits);
                }
            }
            s += ">";
        }
        return s;
    }
    case TypeKind::Enum:
        return nominalName;
    case TypeKind::GenericParam:
        return nominalName;
    case TypeKind::TypeVar:
        switch (typeVarKind)
        {
        case TypeVarKind::Int:
            return "?Int" + std::to_string(typeVarID);
        case TypeVarKind::Float:
            return "?Float" + std::to_string(typeVarID);
        case TypeVarKind::Ptr:
            return "?Ptr" + std::to_string(typeVarID);
        case TypeVarKind::Any:
            return "?T" + std::to_string(typeVarID);
        }
    }
    return "<unknown>";
}

std::string Type::mangle() const
{
    switch (kind)
    {
    case TypeKind::Error:
        return "ERR";
    case TypeKind::Unit:
        return "unit";
    case TypeKind::Void:
        return "void";
    case TypeKind::Bool:
        return "bool";
    case TypeKind::VaList:
        return "va_list";
    case TypeKind::Int:
        if (isPtrSized)
            return isSigned ? "isize" : "usize";
        return (isSigned ? "i" : "u") + std::to_string(bitWidth);
    case TypeKind::Float:
        return "f" + std::to_string(bitWidth);
    case TypeKind::Ptr:
        return (isConstPtr ? "CP" : "P") + (pointee ? pointee->mangle() : "X");
    case TypeKind::Array:
        return "A" + std::to_string(arrayLen) + "_" + (elemType ? elemType->mangle() : "X");
    case TypeKind::FnPtr: {
        std::string s = (abi == AbiKind::C ? "FC" : "FK");
        s += std::to_string(paramTypes.size());
        for (TypePtr p : paramTypes)
            s += "_" + p->mangle();
        if (isVariadic)
            s += "_V";
        s += "_R" + (returnType ? returnType->mangle() : "unit");
        return s;
    }
    case TypeKind::Struct:
    case TypeKind::Union: {
        if (!mangledName.empty())
            return mangledName;
        return nominalName;
    }
    case TypeKind::Enum:
        return "E" + std::to_string(nominalName.size()) + nominalName;
    case TypeKind::GenericParam:
        return "GP" + std::to_string(genericParamIndex);
    case TypeKind::TypeVar:
        return "TV" + std::to_string(typeVarID);
    }
    return "X";
}

TypeContext::TypeContext(const TargetInfo &target) : target_(target)
{
    auto makePrim = [&](TypeKind k, uint16_t bw = 0, bool isSigned = false, bool isPtrSz = false) {
        Type *t = allocType();
        t->kind = k;
        t->bitWidth = bw;
        t->isSigned = isSigned;
        t->isPtrSized = isPtrSz;
        return t;
    };

    errorTy_ = makePrim(TypeKind::Error);
    unitTy_ = makePrim(TypeKind::Unit);
    voidTy_ = makePrim(TypeKind::Void);
    boolTy_ = makePrim(TypeKind::Bool);
    vaListTy_ = makePrim(TypeKind::VaList);

    uint16_t ptrBits = static_cast<uint16_t>(target_.pointerBits());
    i8Ty_ = makePrim(TypeKind::Int, 8, true);
    i16Ty_ = makePrim(TypeKind::Int, 16, true);
    i32Ty_ = makePrim(TypeKind::Int, 32, true);
    i64Ty_ = makePrim(TypeKind::Int, 64, true);
    i128Ty_ = makePrim(TypeKind::Int, 128, true);
    isizeTy_ = makePrim(TypeKind::Int, ptrBits, true, true);

    u8Ty_ = makePrim(TypeKind::Int, 8, false);
    u16Ty_ = makePrim(TypeKind::Int, 16, false);
    u32Ty_ = makePrim(TypeKind::Int, 32, false);
    u64Ty_ = makePrim(TypeKind::Int, 64, false);
    u128Ty_ = makePrim(TypeKind::Int, 128, false);
    usizeTy_ = makePrim(TypeKind::Int, ptrBits, false, true);

    f32Ty_ = makePrim(TypeKind::Float, 32);
    f64Ty_ = makePrim(TypeKind::Float, 64);
}

Type *TypeContext::allocType()
{
    owned_.push_back(std::make_unique<Type>());
    return owned_.back().get();
}

TypePtr TypeContext::lookupPrimitive(const std::string &name) const
{
    if (name == "void")
        return voidTy_;
    if (name == "bool")
        return boolTy_;
    if (name == "va_list")
        return vaListTy_;
    if (name == "i8")
        return i8Ty_;
    if (name == "i16")
        return i16Ty_;
    if (name == "i32")
        return i32Ty_;
    if (name == "i64")
        return i64Ty_;
    if (name == "i128")
        return i128Ty_;
    if (name == "isize")
        return isizeTy_;
    if (name == "u8")
        return u8Ty_;
    if (name == "u16")
        return u16Ty_;
    if (name == "u32")
        return u32Ty_;
    if (name == "u64")
        return u64Ty_;
    if (name == "u128")
        return u128Ty_;
    if (name == "usize")
        return usizeTy_;
    if (name == "f32")
        return f32Ty_;
    if (name == "f64")
        return f64Ty_;
    return nullptr;
}

TypePtr TypeContext::getPtrType(TypePtr pointee, bool isConst)
{
    if (!pointee)
        return errorTy_;
    std::string key;
    key.reserve(20);
    key.append(isConst ? "CP:" : "P:");
    appendPtrKey(key, pointee);
    if (auto it = cache_.find(key); it != cache_.end())
        return it->second;
    Type *t = allocType();
    t->kind = TypeKind::Ptr;
    t->pointee = pointee;
    t->isConstPtr = isConst;
    cache_.emplace(std::move(key), t);
    return t;
}

TypePtr TypeContext::getArrayType(TypePtr elem, uint64_t len)
{
    if (!elem)
        return errorTy_;
    std::string key;
    key.reserve(36);
    key.append("A:");
    appendHexU64(key, len);
    key.push_back(':');
    appendPtrKey(key, elem);
    if (auto it = cache_.find(key); it != cache_.end())
        return it->second;
    Type *t = allocType();
    t->kind = TypeKind::Array;
    t->elemType = elem;
    t->arrayLen = len;
    cache_.emplace(std::move(key), t);
    return t;
}

TypePtr TypeContext::getSymbolicArrayType(TypePtr elem, const std::string &symLen)
{
    if (!elem)
        return errorTy_;
    std::string key;
    key.reserve(symLen.size() + 24);
    key.append("SA:");
    key.append(symLen);
    key.push_back(':');
    appendPtrKey(key, elem);
    if (auto it = cache_.find(key); it != cache_.end())
        return it->second;
    Type *t = allocType();
    t->kind = TypeKind::Array;
    t->elemType = elem;
    t->symbolicArrayLen = symLen;
    cache_.emplace(std::move(key), t);
    return t;
}

TypePtr TypeContext::getFnPtrType(std::vector<TypePtr> params, TypePtr ret, bool isVariadic, AbiKind abi)
{
    if (!ret)
        ret = unitTy_;
    std::string key;
    key.reserve(24 + params.size() * 17);
    key.append(abi == AbiKind::C ? "F:C:" : "F:K:");
    key.push_back(isVariadic ? 'V' : 'N');
    key.push_back(':');
    appendPtrKey(key, ret);
    for (TypePtr p : params)
    {
        key.push_back(':');
        appendPtrKey(key, p);
    }
    if (auto it = cache_.find(key); it != cache_.end())
        return it->second;
    Type *t = allocType();
    t->kind = TypeKind::FnPtr;
    t->paramTypes = std::move(params);
    t->returnType = ret;
    t->isVariadic = isVariadic;
    t->abi = abi;
    cache_.emplace(std::move(key), t);
    return t;
}

std::string TypeContext::mangleGenericInstance(const std::string &baseName, const std::vector<GenericArgVal> &args)
{
    std::string out = "_KR_" + std::to_string(baseName.size()) + baseName;
    if (!args.empty())
    {
        out += "_G";
        for (const auto &a : args)
        {
            out += "_";
            if (a.isType)
            {
                out += a.typeArg ? a.typeArg->mangle() : "X";
            }
            else
            {
                out += "C" + u128ToString(a.constArg.bits);
            }
        }
    }
    return out;
}

TypePtr TypeContext::getStructType(const StructDecl *decl, std::vector<GenericArgVal> args)
{
    if (!decl)
        return errorTy_;
    std::string key;
    key.reserve(20 + args.size() * 20);
    key.append("S:");
    appendPtrKey(key, decl);
    for (const auto &a : args)
    {
        if (a.isType)
        {
            key.append(":T");
            appendPtrKey(key, a.typeArg);
        }
        else
        {
            key.append(":C");
            appendU128Hex(key, a.constArg.bits);
            key.push_back(':');
            appendPtrKey(key, a.constArg.type);
        }
    }
    if (auto it = cache_.find(key); it != cache_.end())
        return it->second;
    Type *t = allocType();
    t->kind = TypeKind::Struct;
    t->nominalName = decl->name;
    t->structDecl = decl;
    t->genericArgs = std::move(args);
    t->mangledName = t->genericArgs.empty() ? ("S" + std::to_string(decl->name.size()) + decl->name)
                                            : mangleGenericInstance(decl->name, t->genericArgs);
    cache_.emplace(std::move(key), t);
    return t;
}

TypePtr TypeContext::getUnionType(const UnionDecl *decl, std::vector<GenericArgVal> args)
{
    if (!decl)
        return errorTy_;
    std::string key;
    key.reserve(20 + args.size() * 20);
    key.append("U:");
    appendPtrKey(key, decl);
    for (const auto &a : args)
    {
        if (a.isType)
        {
            key.append(":T");
            appendPtrKey(key, a.typeArg);
        }
        else
        {
            key.append(":C");
            appendU128Hex(key, a.constArg.bits);
            key.push_back(':');
            appendPtrKey(key, a.constArg.type);
        }
    }
    if (auto it = cache_.find(key); it != cache_.end())
        return it->second;
    Type *t = allocType();
    t->kind = TypeKind::Union;
    t->nominalName = decl->name;
    t->unionDecl = decl;
    t->genericArgs = std::move(args);
    t->mangledName = t->genericArgs.empty() ? ("U" + std::to_string(decl->name.size()) + decl->name)
                                            : mangleGenericInstance(decl->name, t->genericArgs);
    cache_.emplace(std::move(key), t);
    return t;
}

TypePtr TypeContext::getEnumType(const EnumDecl *decl)
{
    if (!decl)
        return errorTy_;
    std::string key;
    key.reserve(20);
    key.append("E:");
    appendPtrKey(key, decl);
    if (auto it = cache_.find(key); it != cache_.end())
        return it->second;
    Type *t = allocType();
    t->kind = TypeKind::Enum;
    t->nominalName = decl->name;
    t->enumDecl = decl;
    cache_.emplace(std::move(key), t);
    return t;
}

TypePtr TypeContext::getGenericParamType(std::string name, uint32_t index)
{
    std::string key;
    key.reserve(name.size() + 16);
    key.append("GP:");
    key.append(name);
    key.push_back(':');
    appendHexU64(key, index);
    if (auto it = cache_.find(key); it != cache_.end())
        return it->second;
    Type *t = allocType();
    t->kind = TypeKind::GenericParam;
    t->nominalName = std::move(name);
    t->genericParamIndex = index;
    cache_.emplace(std::move(key), t);
    return t;
}

TypePtr TypeContext::freshTypeVar(TypeVarKind kind)
{
    Type *t = allocType();
    t->kind = TypeKind::TypeVar;
    t->typeVarID = nextTypeVarID_++;
    t->typeVarKind = kind;
    return t;
}

bool TypeContext::equals(TypePtr a, TypePtr b)
{
    if (a == b)
        return true;
    if (!a || !b)
        return false;
    if (a->kind != b->kind)
        return false;
    switch (a->kind)
    {
    case TypeKind::Int:
        return a->bitWidth == b->bitWidth && a->isSigned == b->isSigned && a->isPtrSized == b->isPtrSized;
    case TypeKind::Float:
        return a->bitWidth == b->bitWidth;
    case TypeKind::Ptr:
        return a->isConstPtr == b->isConstPtr && equals(a->pointee, b->pointee);
    case TypeKind::Array:
        return a->arrayLen == b->arrayLen && a->symbolicArrayLen == b->symbolicArrayLen &&
               equals(a->elemType, b->elemType);
    case TypeKind::FnPtr:
        if (a->abi != b->abi || a->isVariadic != b->isVariadic || a->paramTypes.size() != b->paramTypes.size() ||
            !equals(a->returnType, b->returnType))
        {
            return false;
        }
        for (size_t i = 0; i < a->paramTypes.size(); ++i)
        {
            if (!equals(a->paramTypes[i], b->paramTypes[i]))
                return false;
        }
        return true;
    case TypeKind::Struct:
        return a->structDecl == b->structDecl && a->genericArgs == b->genericArgs;
    case TypeKind::Union:
        return a->unionDecl == b->unionDecl && a->genericArgs == b->genericArgs;
    case TypeKind::Enum:
        return a->enumDecl == b->enumDecl;
    case TypeKind::GenericParam:
        return a->genericParamIndex == b->genericParamIndex && a->nominalName == b->nominalName;
    case TypeKind::TypeVar:
        return a->typeVarID == b->typeVarID;
    default:
        return true;
    }
}

bool TypeContext::isImplicitlyConvertible(TypePtr from, TypePtr to)
{
    if (!from || !to)
        return false;
    if (from->isError() || to->isError())
        return true;
    if (equals(from, to))
        return true;
    // Safe qualification conversion: *T -> const *T (exact pointee match)
    if (from->isPtr() && to->isPtr())
    {
        if (!from->isConstPtr && to->isConstPtr && equals(from->pointee, to->pointee))
        {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// ASTContext deep clone helpers (clean Monomorphizer foundation)
// ---------------------------------------------------------------------------

TypeExpr *ASTContext::cloneTypeExpr(const TypeExpr *t)
{
    if (!t)
        return nullptr;
    auto *c = create<TypeExpr>();
    c->kind = t->kind;
    c->range = t->range;
    c->abi = t->abi;
    c->isVariadic = t->isVariadic;
    for (const auto &seg : t->path)
    {
        PathSegment ns;
        ns.name = seg.name;
        ns.range = seg.range;
        for (const auto &ga : seg.genericArgs)
        {
            GenericArg nga;
            nga.isConst = ga.isConst;
            nga.range = ga.range;
            nga.typeArg = cloneTypeExpr(ga.typeArg);
            nga.constExpr = cloneExpr(ga.constExpr);
            ns.genericArgs.push_back(std::move(nga));
        }
        c->path.push_back(std::move(ns));
    }
    c->pointee = cloneTypeExpr(t->pointee);
    c->elemType = cloneTypeExpr(t->elemType);
    c->arrayLen = cloneExpr(t->arrayLen);
    for (TypeExpr *p : t->paramTypes)
        c->paramTypes.push_back(cloneTypeExpr(p));
    c->retType = cloneTypeExpr(t->retType);
    return c;
}

Pattern *ASTContext::clonePattern(const Pattern *p)
{
    if (!p)
        return nullptr;
    auto *c = create<Pattern>();
    c->kind = p->kind;
    c->range = p->range;
    c->intStart = p->intStart;
    c->intEnd = p->intEnd;
    c->isInclusive = p->isInclusive;
    c->boolVal = p->boolVal;
    c->enumName = p->enumName;
    c->variantName = p->variantName;
    for (Pattern *alt : p->alternatives)
        c->alternatives.push_back(clonePattern(alt));
    return c;
}

Stmt *ASTContext::cloneStmt(const Stmt *s)
{
    if (!s)
        return nullptr;
    auto *c = create<Stmt>();
    c->kind = s->kind;
    c->range = s->range;
    c->isWildcard = s->isWildcard;
    c->varName = s->varName;
    c->nameRange = s->nameRange;
    c->varType = cloneTypeExpr(s->varType);
    c->initExpr = cloneExpr(s->initExpr);
    c->expr = cloneExpr(s->expr);
    c->hasSemi = s->hasSemi;
    if (s->constDecl)
    {
        auto *cd = create<ConstDecl>();
        cd->rawAttrs = s->constDecl->rawAttrs;
        cd->attrs = s->constDecl->attrs;
        cd->name = s->constDecl->name;
        cd->range = s->constDecl->range;
        cd->nameRange = s->constDecl->nameRange;
        cd->type = cloneTypeExpr(s->constDecl->type);
        cd->valueExpr = cloneExpr(s->constDecl->valueExpr);
        c->constDecl = cd;
    }
    return c;
}

Expr *ASTContext::cloneExpr(const Expr *e)
{
    if (!e)
        return nullptr;
    auto *c = create<Expr>();
    c->kind = e->kind;
    c->range = e->range;
    c->intVal = e->intVal;
    c->floatVal = e->floatVal;
    c->boolVal = e->boolVal;
    c->byteVal = e->byteVal;
    c->strVal = e->strVal;
    c->numSuffix = e->numSuffix;
    for (const auto &ga : e->genericArgs)
    {
        GenericArg nga;
        nga.isConst = ga.isConst;
        nga.range = ga.range;
        nga.typeArg = cloneTypeExpr(ga.typeArg);
        nga.constExpr = cloneExpr(ga.constExpr);
        c->genericArgs.push_back(std::move(nga));
    }
    for (const auto &seg : e->path)
    {
        PathSegment ns;
        ns.name = seg.name;
        ns.range = seg.range;
        for (const auto &ga : seg.genericArgs)
        {
            GenericArg nga;
            nga.isConst = ga.isConst;
            nga.range = ga.range;
            nga.typeArg = cloneTypeExpr(ga.typeArg);
            nga.constExpr = cloneExpr(ga.constExpr);
            ns.genericArgs.push_back(std::move(nga));
        }
        c->path.push_back(std::move(ns));
    }
    c->op = e->op;
    c->lhs = cloneExpr(e->lhs);
    c->rhs = cloneExpr(e->rhs);
    c->castType = cloneTypeExpr(e->castType);
    c->callee = cloneExpr(e->callee);
    for (Expr *a : e->args)
        c->args.push_back(cloneExpr(a));
    c->memberName = e->memberName;
    c->memberRange = e->memberRange;
    c->isArrow = e->isArrow;
    for (const auto &fi : e->fieldInits)
    {
        FieldInit nfi;
        nfi.name = fi.name;
        nfi.range = fi.range;
        nfi.value = cloneExpr(fi.value);
        c->fieldInits.push_back(std::move(nfi));
    }
    for (Expr *el : e->elements)
        c->elements.push_back(cloneExpr(el));
    c->repeatCount = cloneExpr(e->repeatCount);
    c->queryType = cloneTypeExpr(e->queryType);
    c->queryExpr = cloneExpr(e->queryExpr);
    c->queryIsType = e->queryIsType;
    c->offsetofField = e->offsetofField;
    for (Stmt *st : e->stmts)
        c->stmts.push_back(cloneStmt(st));
    c->tailExpr = cloneExpr(e->tailExpr);
    c->cond = cloneExpr(e->cond);
    c->thenBranch = cloneExpr(e->thenBranch);
    c->elseBranch = cloneExpr(e->elseBranch);
    c->scrutinee = cloneExpr(e->scrutinee);
    for (const auto &arm : e->arms)
    {
        MatchArm na;
        na.pattern = clonePattern(arm.pattern);
        na.body = cloneExpr(arm.body);
        na.range = arm.range;
        c->arms.push_back(std::move(na));
    }
    return c;
}

} // namespace krust
