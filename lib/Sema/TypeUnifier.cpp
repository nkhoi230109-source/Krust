#include "krust/Sema/TypeUnifier.h"

namespace krust
{

TypePtr TypeUnifier::resolve(TypePtr t) const
{
    while (t && t->isTypeVar())
    {
        auto it = bindings_.find(t->typeVarID);
        if (it == bindings_.end() || it->second == t)
            break;
        t = it->second;
    }
    return t;
}

TypePtr TypeUnifier::resolveDeep(TypePtr t) const
{
    t = resolve(t);
    if (!t)
        return nullptr;
    switch (t->kind)
    {
    case TypeKind::Ptr:
        return types_.getPtrType(resolveDeep(t->pointee), t->isConstPtr);
    case TypeKind::Array:
        if (!t->symbolicArrayLen.empty())
        {
            return types_.getSymbolicArrayType(resolveDeep(t->elemType), t->symbolicArrayLen);
        }
        return types_.getArrayType(resolveDeep(t->elemType), t->arrayLen);
    case TypeKind::FnPtr: {
        std::vector<TypePtr> ps;
        ps.reserve(t->paramTypes.size());
        for (TypePtr p : t->paramTypes)
            ps.push_back(resolveDeep(p));
        return types_.getFnPtrType(std::move(ps), resolveDeep(t->returnType), t->isVariadic, t->abi);
    }
    case TypeKind::Struct:
    case TypeKind::Union: {
        if (t->genericArgs.empty())
            return t;
        std::vector<GenericArgVal> args;
        for (const auto &ga : t->genericArgs)
        {
            if (ga.isType)
                args.push_back(GenericArgVal::fromType(resolveDeep(ga.typeArg)));
            else
                args.push_back(ga);
        }
        return t->isStruct() ? types_.getStructType(t->structDecl, std::move(args))
                             : types_.getUnionType(t->unionDecl, std::move(args));
    }
    default:
        return t;
    }
}

void TypeUnifier::bind(uint32_t varID, TypePtr t)
{
    bindings_[varID] = t;
}

bool TypeUnifier::occursIn(uint32_t varID, TypePtr t) const
{
    t = resolve(t);
    if (!t)
        return false;
    if (t->isTypeVar())
        return t->typeVarID == varID;
    switch (t->kind)
    {
    case TypeKind::Ptr:
        return occursIn(varID, t->pointee);
    case TypeKind::Array:
        return occursIn(varID, t->elemType);
    case TypeKind::FnPtr:
        if (occursIn(varID, t->returnType))
            return true;
        for (TypePtr p : t->paramTypes)
            if (occursIn(varID, p))
                return true;
        return false;
    case TypeKind::Struct:
    case TypeKind::Union:
        for (const auto &ga : t->genericArgs)
        {
            if (ga.isType && occursIn(varID, ga.typeArg))
                return true;
        }
        return false;
    default:
        return false;
    }
}

bool TypeUnifier::bindVar(TypePtr var, TypePtr other)
{
    var = resolve(var);
    other = resolve(other);
    if (var == other)
        return true;
    if (!var->isTypeVar())
        return false;
    if (other->isError())
    {
        bind(var->typeVarID, other);
        return true;
    }
    if (occursIn(var->typeVarID, other))
        return false;

    if (other->isTypeVar())
    {
        // Prefer keeping the more constrained variable kind
        auto rank = [](TypeVarKind k) {
            switch (k)
            {
            case TypeVarKind::Any:
                return 0;
            case TypeVarKind::Int:
                return 1;
            case TypeVarKind::Float:
                return 1;
            case TypeVarKind::Ptr:
                return 1;
            }
            return 0;
        };
        if (var->typeVarKind != TypeVarKind::Any && other->typeVarKind != TypeVarKind::Any &&
            var->typeVarKind != other->typeVarKind)
        {
            return false;
        }
        if (rank(var->typeVarKind) > rank(other->typeVarKind))
        {
            bind(other->typeVarID, var);
        }
        else
        {
            bind(var->typeVarID, other);
        }
        return true;
    }

    switch (var->typeVarKind)
    {
    case TypeVarKind::Any:
        bind(var->typeVarID, other);
        return true;
    case TypeVarKind::Int:
        if (other->isInt())
        {
            bind(var->typeVarID, other);
            return true;
        }
        return false;
    case TypeVarKind::Float:
        if (other->isFloat())
        {
            bind(var->typeVarID, other);
            return true;
        }
        return false;
    case TypeVarKind::Ptr:
        if (other->isPtr() || other->isFnPtr())
        {
            bind(var->typeVarID, other);
            return true;
        }
        return false;
    }
    return false;
}

bool TypeUnifier::unify(TypePtr a, TypePtr b)
{
    a = resolve(a);
    b = resolve(b);
    if (!a || !b)
        return false;
    if (a->isError() || b->isError())
        return true;
    if (a == b)
        return true;

    if (a->isTypeVar())
        return bindVar(a, b);
    if (b->isTypeVar())
        return bindVar(b, a);

    if (a->kind != b->kind)
        return false;
    switch (a->kind)
    {
    case TypeKind::Int:
        return a->bitWidth == b->bitWidth && a->isSigned == b->isSigned && a->isPtrSized == b->isPtrSized;
    case TypeKind::Float:
        return a->bitWidth == b->bitWidth;
    case TypeKind::Ptr:
        return a->isConstPtr == b->isConstPtr && unify(a->pointee, b->pointee);
    case TypeKind::Array:
        return a->arrayLen == b->arrayLen && a->symbolicArrayLen == b->symbolicArrayLen &&
               unify(a->elemType, b->elemType);
    case TypeKind::FnPtr:
        if (a->abi != b->abi || a->isVariadic != b->isVariadic || a->paramTypes.size() != b->paramTypes.size())
        {
            return false;
        }
        for (size_t i = 0; i < a->paramTypes.size(); ++i)
        {
            if (!unify(a->paramTypes[i], b->paramTypes[i]))
                return false;
        }
        return unify(a->returnType, b->returnType);
    case TypeKind::Struct:
        if (a->structDecl != b->structDecl || a->genericArgs.size() != b->genericArgs.size())
            return false;
        for (size_t i = 0; i < a->genericArgs.size(); ++i)
        {
            if (a->genericArgs[i].isType != b->genericArgs[i].isType)
                return false;
            if (a->genericArgs[i].isType)
            {
                if (!unify(a->genericArgs[i].typeArg, b->genericArgs[i].typeArg))
                    return false;
            }
            else if (!(a->genericArgs[i].constArg == b->genericArgs[i].constArg))
            {
                return false;
            }
        }
        return true;
    case TypeKind::Union:
        if (a->unionDecl != b->unionDecl || a->genericArgs.size() != b->genericArgs.size())
            return false;
        for (size_t i = 0; i < a->genericArgs.size(); ++i)
        {
            if (a->genericArgs[i].isType != b->genericArgs[i].isType)
                return false;
            if (a->genericArgs[i].isType)
            {
                if (!unify(a->genericArgs[i].typeArg, b->genericArgs[i].typeArg))
                    return false;
            }
            else if (!(a->genericArgs[i].constArg == b->genericArgs[i].constArg))
            {
                return false;
            }
        }
        return true;
    case TypeKind::Enum:
        return a->enumDecl == b->enumDecl;
    case TypeKind::GenericParam:
        return a->genericParamIndex == b->genericParamIndex && a->nominalName == b->nominalName;
    default:
        return true;
    }
}

bool TypeUnifier::unifyAssignable(TypePtr from, TypePtr to)
{
    from = resolve(from);
    to = resolve(to);
    if (!from || !to)
        return false;
    if (from->isError() || to->isError())
        return true;
    if (from == to)
        return true;
    if (from->isTypeVar() && from->typeVarKind == TypeVarKind::Ptr && (to->isPtr() || to->isFnPtr()))
    {
        bind(from->typeVarID, to);
        return true;
    }
    if (from->isPtr() && to->isPtr() && !from->isConstPtr && to->isConstPtr)
    {
        return unify(from->pointee, to->pointee);
    }
    return unify(from, to);
}

void TypeUnifier::finalizeDefaults()
{
    // Repeat a couple times in case chains exist
    for (uint32_t pass = 0; pass < 2; ++pass)
    {
        std::vector<uint32_t> keys;
        keys.reserve(bindings_.size());
        for (const auto &kv : bindings_)
            keys.push_back(kv.first);
        for (uint32_t id : keys)
        {
            TypePtr resolved = resolve(bindings_[id]);
            if (resolved && resolved->isTypeVar())
            {
                if (resolved->typeVarKind == TypeVarKind::Int)
                {
                    bindings_[resolved->typeVarID] = types_.i32Ty();
                }
                else if (resolved->typeVarKind == TypeVarKind::Float)
                {
                    bindings_[resolved->typeVarID] = types_.f64Ty();
                }
            }
        }
    }
}

TypePtr TypeUnifier::resolveFinal(TypePtr t) const
{
    t = resolve(t);
    if (!t)
        return nullptr;
    if (t->isTypeVar())
    {
        if (t->typeVarKind == TypeVarKind::Int)
            return types_.i32Ty();
        if (t->typeVarKind == TypeVarKind::Float)
            return types_.f64Ty();
        return t;
    }
    switch (t->kind)
    {
    case TypeKind::Ptr:
        return types_.getPtrType(resolveFinal(t->pointee), t->isConstPtr);
    case TypeKind::Array:
        if (!t->symbolicArrayLen.empty())
        {
            return types_.getSymbolicArrayType(resolveFinal(t->elemType), t->symbolicArrayLen);
        }
        return types_.getArrayType(resolveFinal(t->elemType), t->arrayLen);
    case TypeKind::FnPtr: {
        std::vector<TypePtr> ps;
        ps.reserve(t->paramTypes.size());
        for (TypePtr p : t->paramTypes)
            ps.push_back(resolveFinal(p));
        return types_.getFnPtrType(std::move(ps), resolveFinal(t->returnType), t->isVariadic, t->abi);
    }
    case TypeKind::Struct:
    case TypeKind::Union: {
        if (t->genericArgs.empty())
            return t;
        std::vector<GenericArgVal> args;
        for (const auto &ga : t->genericArgs)
        {
            if (ga.isType)
                args.push_back(GenericArgVal::fromType(resolveFinal(ga.typeArg)));
            else
                args.push_back(ga);
        }
        return t->isStruct() ? types_.getStructType(t->structDecl, std::move(args))
                             : types_.getUnionType(t->unionDecl, std::move(args));
    }
    default:
        return t;
    }
}

bool TypeUnifier::hasUnresolvedVar(TypePtr t) const
{
    t = resolveFinal(t);
    if (!t)
        return false;
    return t->containsTypeVar();
}

} // namespace krust
