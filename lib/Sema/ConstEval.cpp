#include "krust/Sema/ConstEval.h"

#include <cmath>
#include <limits>

namespace krust
{

ConstEvaluator::ConstEvaluator(TypeContext &types, LayoutCalculator &layout, DiagnosticsEngine &diags,
                               ScopeStack &scopes, TypeResolverFn resolveType, ConstEnsureFn ensureConst,
                               EnumEnsureFn ensureEnum)
    : types_(types), layout_(layout), diags_(diags), scopes_(scopes), resolveType_(std::move(resolveType)),
      ensureConst_(std::move(ensureConst)), ensureEnum_(std::move(ensureEnum))
{}

bool ConstEvaluator::fitsInIntType(KrustI128 val, TypePtr intTy, bool wasNegated, KrustU128 rawUnsigned) const
{
    if (!intTy || !intTy->isInt())
        return true;
    uint16_t bw = intTy->bitWidth;
    if (intTy->isSigned)
    {
        if (bw == 128)
            return true;
        KrustI128 maxV = (static_cast<KrustI128>(1) << (bw - 1)) - 1;
        KrustI128 minV = -(static_cast<KrustI128>(1) << (bw - 1));
        if (!wasNegated && rawUnsigned > static_cast<KrustU128>(maxV))
            return false;
        return val >= minV && val <= maxV;
    }
    else
    {
        if (wasNegated && val < 0)
            return false;
        if (bw == 128)
            return true;
        KrustU128 maxV = (static_cast<KrustU128>(1) << bw) - 1;
        return rawUnsigned <= maxV;
    }
}

std::optional<ConstValue> ConstEvaluator::eval(const Expr *e, TypePtr expectedType)
{
    if (!e)
        return std::nullopt;
    switch (e->kind)
    {
    case ExprKind::Paren:
        return eval(e->lhs, expectedType);

    case ExprKind::Block:
        if (e->stmts.empty() && e->tailExpr)
        {
            return eval(e->tailExpr, expectedType);
        }
        diags_.error(DiagID::InvalidConstExpr, e->range,
                     "constant block expression must contain only a single tail expression");
        return std::nullopt;

    case ExprKind::IntLit: {
        ConstValue v;
        v.kind = ConstValue::Kind::Int;
        v.intBits = e->intVal;
        TypePtr ty = expectedType;
        if (!e->numSuffix.empty())
        {
            ty = types_.lookupPrimitive(e->numSuffix);
        }
        if (!ty || !ty->isInt())
            ty = types_.i64Ty();
        v.isSigned = ty->isSigned;
        v.bitWidth = ty->bitWidth;
        v.type = ty;
        return v;
    }
    case ExprKind::ByteLit: {
        ConstValue v;
        v.kind = ConstValue::Kind::Int;
        v.intBits = e->byteVal;
        v.isSigned = false;
        v.bitWidth = 8;
        v.type = types_.u8Ty();
        return v;
    }
    case ExprKind::BoolLit: {
        ConstValue v;
        v.kind = ConstValue::Kind::Bool;
        v.boolVal = e->boolVal;
        v.intBits = e->boolVal ? 1 : 0;
        v.isSigned = false;
        v.bitWidth = 1;
        v.type = types_.boolTy();
        return v;
    }
    case ExprKind::FloatLit: {
        ConstValue v;
        v.kind = ConstValue::Kind::Float;
        v.floatVal = e->floatVal;
        v.type = (e->numSuffix == "f32") ? types_.f32Ty() : types_.f64Ty();
        return v;
    }
    case ExprKind::SizeOf: {
        TypePtr q = e->resolvedAggregateType;
        if (!q && e->queryType && resolveType_)
            q = resolveType_(e->queryType);
        if (!q || q->isError() || q->containsGenericOrUnresolved() || q->isOpaqueAggregate())
        {
            diags_.error(DiagID::InvalidConstExpr, e->range,
                         q && q->isOpaqueAggregate()
                             ? "cannot evaluate sizeof on opaque type '" + q->toString() + "'"
                             : "cannot evaluate sizeof in constant context");
            return std::nullopt;
        }
        ConstValue v;
        v.kind = ConstValue::Kind::Int;
        v.intBits = layout_.sizeOf(q, e->range);
        v.isSigned = false;
        v.bitWidth = types_.usizeTy()->bitWidth;
        v.type = types_.usizeTy();
        return v;
    }
    case ExprKind::AlignOf: {
        TypePtr q = e->resolvedAggregateType;
        if (!q && e->queryType && resolveType_)
            q = resolveType_(e->queryType);
        if (!q || q->isError() || q->containsGenericOrUnresolved() || q->isOpaqueAggregate())
        {
            diags_.error(DiagID::InvalidConstExpr, e->range,
                         q && q->isOpaqueAggregate()
                             ? "cannot evaluate alignof on opaque type '" + q->toString() + "'"
                             : "cannot evaluate alignof in constant context");
            return std::nullopt;
        }
        ConstValue v;
        v.kind = ConstValue::Kind::Int;
        v.intBits = layout_.alignOf(q, e->range);
        v.isSigned = false;
        v.bitWidth = types_.usizeTy()->bitWidth;
        v.type = types_.usizeTy();
        return v;
    }
    case ExprKind::OffsetOf: {
        TypePtr q = e->resolvedAggregateType;
        if (!q && e->queryType && resolveType_)
            q = resolveType_(e->queryType);
        if (!q || !q->isAggregate() || q->isOpaqueAggregate())
        {
            diags_.error(DiagID::InvalidOffsetOf, e->range,
                         q && q->isOpaqueAggregate()
                             ? "cannot evaluate offsetof on opaque type '" + q->toString() + "'"
                             : "offsetof requires a struct or union type");
            return std::nullopt;
        }
        uint64_t off = 0;
        if (!layout_.findFieldOffset(q, e->offsetofField, off, e->range))
        {
            diags_.error(DiagID::MemberNotFound, e->memberRange,
                         "field '" + e->offsetofField + "' not found in '" + q->toString() + "'");
            return std::nullopt;
        }
        ConstValue v;
        v.kind = ConstValue::Kind::Int;
        v.intBits = off;
        v.isSigned = false;
        v.bitWidth = types_.usizeTy()->bitWidth;
        v.type = types_.usizeTy();
        return v;
    }
    case ExprKind::Path: {
        if (e->path.size() == 1)
        {
            auto *sym = scopes_.lookupValue(e->path[0].name);
            if (!sym)
            {
                diags_.error(DiagID::InvalidConstExpr, e->range,
                             "symbol '" + e->path[0].name + "' is not a compile-time constant");
                return std::nullopt;
            }
            if (sym->kind == BindingKind::Const)
            {
                auto *cd = static_cast<const ConstDecl *>(sym->decl);
                if (!cd->evaluated && (!ensureConst_ || !ensureConst_(cd)))
                    return std::nullopt;
                if (!cd->evaluated)
                    return std::nullopt;
                ConstValue v;
                v.type = cd->resolvedType;
                if (cd->resolvedType->isBool())
                {
                    v.kind = ConstValue::Kind::Bool;
                    v.boolVal = cd->resolvedBoolVal;
                    v.intBits = cd->resolvedBoolVal ? 1 : 0;
                }
                else if (cd->resolvedType->isFloat())
                {
                    v.kind = ConstValue::Kind::Float;
                    v.floatVal = cd->resolvedFloatVal;
                }
                else
                {
                    v.kind = ConstValue::Kind::Int;
                    v.intBits = cd->resolvedIntVal;
                    v.isSigned = cd->resolvedType->isSigned;
                    v.bitWidth = cd->resolvedType->bitWidth;
                }
                return v;
            }
            if (sym->kind == BindingKind::ConstGeneric)
            {
                ConstValue v;
                v.kind = ConstValue::Kind::Int;
                v.intBits = sym->constGenericVal;
                v.type = sym->type;
                v.isSigned = sym->type && sym->type->isSigned;
                v.bitWidth = sym->type ? sym->type->bitWidth : 64;
                return v;
            }
        }
        else if (e->path.size() == 2)
        {
            auto *tsym = scopes_.lookupType(e->path[0].name);
            if (tsym && tsym->kind == TypeSymbolKind::Enum)
            {
                auto *ed = static_cast<const EnumDecl *>(tsym->decl);
                if (!ed->evaluated && ensureEnum_ && !ensureEnum_(ed))
                    return std::nullopt;
                for (const auto &var : ed->variants)
                {
                    if (var.name == e->path[1].name)
                    {
                        ConstValue v;
                        v.kind = ConstValue::Kind::Int;
                        v.intBits = static_cast<KrustU128>(var.resolvedValue);
                        v.isSigned = ed->resolvedUnderlyingType ? ed->resolvedUnderlyingType->isSigned : true;
                        v.bitWidth = ed->resolvedUnderlyingType ? ed->resolvedUnderlyingType->bitWidth : 32;
                        v.type = types_.getEnumType(ed);
                        return v;
                    }
                }
            }
        }
        diags_.error(DiagID::InvalidConstExpr, e->range, "expression is not a compile-time constant");
        return std::nullopt;
    }
    case ExprKind::Unary: {
        auto sub = eval(e->lhs, expectedType);
        if (!sub)
            return std::nullopt;
        if (e->op == TokenKind::Minus)
        {
            if (sub->kind == ConstValue::Kind::Float)
            {
                sub->floatVal = -sub->floatVal;
                return sub;
            }
            if (sub->kind == ConstValue::Kind::Int)
            {
                sub->intBits = static_cast<KrustU128>(-static_cast<KrustI128>(sub->intBits));
                sub->isSigned = true;
                return sub;
            }
        }
        else if (e->op == TokenKind::Bang)
        {
            if (sub->kind == ConstValue::Kind::Bool)
            {
                sub->boolVal = !sub->boolVal;
                sub->intBits = sub->boolVal ? 1 : 0;
                return sub;
            }
            if (sub->kind == ConstValue::Kind::Int)
            {
                KrustU128 mask = (sub->bitWidth >= 128) ? ~static_cast<KrustU128>(0)
                                                        : ((static_cast<KrustU128>(1) << sub->bitWidth) - 1);
                sub->intBits = (~sub->intBits) & mask;
                return sub;
            }
        }
        diags_.error(DiagID::InvalidConstExpr, e->range, "unsupported unary operator in constant expression");
        return std::nullopt;
    }
    case ExprKind::Cast: {
        auto sub = eval(e->lhs);
        if (!sub || !resolveType_)
            return std::nullopt;
        TypePtr target = resolveType_(e->castType);
        if (!target || target->isError())
            return std::nullopt;
        ConstValue out = *sub;
        out.type = target;
        if (target->isInt())
        {
            if (sub->kind == ConstValue::Kind::Float)
            {
                if (!std::isfinite(sub->floatVal))
                {
                    diags_.error(DiagID::InvalidConstExpr, e->range,
                                 "cannot cast non-finite float to integer in constant expression");
                    return std::nullopt;
                }
                if (target->isSigned)
                {
                    out.intBits = static_cast<KrustU128>(static_cast<KrustI128>(sub->floatVal));
                }
                else if (sub->floatVal < 0.0)
                {
                    out.intBits = 0;
                }
                else
                {
                    out.intBits = static_cast<KrustU128>(sub->floatVal);
                }
            }
            else if (sub->kind == ConstValue::Kind::Bool)
            {
                out.intBits = sub->boolVal ? 1 : 0;
            }
            out.kind = ConstValue::Kind::Int;
            out.isSigned = target->isSigned;
            out.bitWidth = target->bitWidth;
            if (target->bitWidth < 128)
            {
                KrustU128 mask = (static_cast<KrustU128>(1) << target->bitWidth) - 1;
                out.intBits &= mask;
                if (target->isSigned && (out.intBits & (static_cast<KrustU128>(1) << (target->bitWidth - 1))))
                {
                    out.intBits |= ~mask;
                }
            }
            return out;
        }
        if (target->isFloat())
        {
            out.kind = ConstValue::Kind::Float;
            if (sub->kind == ConstValue::Kind::Int)
            {
                out.floatVal = sub->isSigned ? static_cast<double>(sub->asSigned()) : static_cast<double>(sub->intBits);
            }
            return out;
        }
        if (target->isEnum())
        {
            out.kind = ConstValue::Kind::Int;
            return out;
        }
        if (target->isPtr() && sub->kind == ConstValue::Kind::Int)
        {
            return out;
        }
        diags_.error(DiagID::InvalidConstExpr, e->range, "unsupported cast in constant expression");
        return std::nullopt;
    }
    case ExprKind::Binary: {
        auto lhs = eval(e->lhs, expectedType);
        auto rhs = eval(e->rhs, expectedType);
        if (!lhs || !rhs)
            return std::nullopt;
        if (lhs->kind == ConstValue::Kind::Bool && rhs->kind == ConstValue::Kind::Bool)
        {
            ConstValue out;
            out.kind = ConstValue::Kind::Bool;
            out.type = types_.boolTy();
            switch (e->op)
            {
            case TokenKind::AmpAmp:
                out.boolVal = lhs->boolVal && rhs->boolVal;
                return out;
            case TokenKind::PipePipe:
                out.boolVal = lhs->boolVal || rhs->boolVal;
                return out;
            case TokenKind::EqEq:
                out.boolVal = lhs->boolVal == rhs->boolVal;
                return out;
            case TokenKind::BangEq:
                out.boolVal = lhs->boolVal != rhs->boolVal;
                return out;
            default:
                break;
            }
        }
        if (lhs->kind == ConstValue::Kind::Int && rhs->kind == ConstValue::Kind::Int)
        {
            bool isSigned = lhs->isSigned || rhs->isSigned;
            KrustU128 lu = lhs->intBits;
            KrustU128 ru = rhs->intBits;
            KrustI128 ls = lhs->asSigned();
            KrustI128 rs = rhs->asSigned();

            ConstValue out;
            out.kind = ConstValue::Kind::Int;
            out.type = expectedType && expectedType->isInt() ? expectedType : lhs->type;
            out.isSigned = isSigned;
            out.bitWidth = out.type ? out.type->bitWidth : 64;

            auto boolRes = [&](bool b) {
                ConstValue r;
                r.kind = ConstValue::Kind::Bool;
                r.boolVal = b;
                r.intBits = b ? 1 : 0;
                r.type = types_.boolTy();
                return r;
            };

            switch (e->op)
            {
            case TokenKind::Plus:
                out.intBits = lu + ru;
                return out;
            case TokenKind::Minus:
                out.intBits = lu - ru;
                return out;
            case TokenKind::Star:
                out.intBits = lu * ru;
                return out;
            case TokenKind::Slash:
                if (ru == 0)
                {
                    diags_.error(DiagID::ConstDivisionByZero, e->range, "division by zero in constant expression");
                    return std::nullopt;
                }
                if (isSigned && ls == static_cast<KrustI128>(static_cast<KrustU128>(1) << 127) && rs == -1)
                {
                    diags_.error(DiagID::InvalidConstExpr, e->range, "signed integer overflow in constant expression");
                    return std::nullopt;
                }
                out.intBits = isSigned ? static_cast<KrustU128>(ls / rs) : (lu / ru);
                return out;
            case TokenKind::Percent:
                if (ru == 0)
                {
                    diags_.error(DiagID::ConstDivisionByZero, e->range, "modulo by zero in constant expression");
                    return std::nullopt;
                }
                if (isSigned && ls == static_cast<KrustI128>(static_cast<KrustU128>(1) << 127) && rs == -1)
                {
                    diags_.error(DiagID::InvalidConstExpr, e->range, "signed integer overflow in constant expression");
                    return std::nullopt;
                }
                out.intBits = isSigned ? static_cast<KrustU128>(ls % rs) : (lu % ru);
                return out;
            case TokenKind::Amp:
                out.intBits = lu & ru;
                return out;
            case TokenKind::Pipe:
                out.intBits = lu | ru;
                return out;
            case TokenKind::Caret:
                out.intBits = lu ^ ru;
                return out;
            case TokenKind::Shl:
                out.intBits = lu << (ru & 127);
                return out;
            case TokenKind::Shr:
                out.intBits = isSigned ? static_cast<KrustU128>(ls >> (ru & 127)) : (lu >> (ru & 127));
                return out;
            case TokenKind::EqEq:
                return boolRes(lu == ru);
            case TokenKind::BangEq:
                return boolRes(lu != ru);
            case TokenKind::Lt:
                return boolRes(isSigned ? (ls < rs) : (lu < ru));
            case TokenKind::LtEq:
                return boolRes(isSigned ? (ls <= rs) : (lu <= ru));
            case TokenKind::Gt:
                return boolRes(isSigned ? (ls > rs) : (lu > ru));
            case TokenKind::GtEq:
                return boolRes(isSigned ? (ls >= rs) : (lu >= ru));
            default:
                break;
            }
        }
        if (lhs->kind == ConstValue::Kind::Float && rhs->kind == ConstValue::Kind::Float)
        {
            auto boolRes = [&](bool b) {
                ConstValue r;
                r.kind = ConstValue::Kind::Bool;
                r.boolVal = b;
                r.intBits = b ? 1 : 0;
                r.type = types_.boolTy();
                return r;
            };
            ConstValue out;
            out.kind = ConstValue::Kind::Float;
            out.type = lhs->type;
            switch (e->op)
            {
            case TokenKind::Plus:
                out.floatVal = lhs->floatVal + rhs->floatVal;
                return out;
            case TokenKind::Minus:
                out.floatVal = lhs->floatVal - rhs->floatVal;
                return out;
            case TokenKind::Star:
                out.floatVal = lhs->floatVal * rhs->floatVal;
                return out;
            case TokenKind::Slash:
                out.floatVal = lhs->floatVal / rhs->floatVal;
                return out;
            case TokenKind::EqEq:
                return boolRes(lhs->floatVal == rhs->floatVal);
            case TokenKind::BangEq:
                return boolRes(lhs->floatVal != rhs->floatVal);
            case TokenKind::Lt:
                return boolRes(lhs->floatVal < rhs->floatVal);
            case TokenKind::LtEq:
                return boolRes(lhs->floatVal <= rhs->floatVal);
            case TokenKind::Gt:
                return boolRes(lhs->floatVal > rhs->floatVal);
            case TokenKind::GtEq:
                return boolRes(lhs->floatVal >= rhs->floatVal);
            default:
                break;
            }
        }
        diags_.error(DiagID::InvalidConstExpr, e->range, "unsupported binary operator in constant expression");
        return std::nullopt;
    }
    default:
        diags_.error(DiagID::InvalidConstExpr, e->range, "expression is not a compile-time constant");
        return std::nullopt;
    }
}

} // namespace krust
