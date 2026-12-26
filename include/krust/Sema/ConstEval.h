#pragma once

#include "krust/AST/AST.h"
#include "krust/AST/Type.h"
#include "krust/Basic/Diagnostic.h"
#include "krust/Sema/Layout.h"
#include "krust/Sema/Scope.h"

#include <functional>
#include <optional>

namespace krust {

struct ConstValue {
    enum class Kind { Int, Float, Bool };
    Kind kind = Kind::Int;
    KrustU128 intBits = 0;
    bool isSigned = true;
    uint16_t bitWidth = 64;
    double floatVal = 0.0;
    bool boolVal = false;
    TypePtr type = nullptr;
    // An unsuffixed literal (or arithmetic on only such literals) adapts to the other operand's type.
    bool untyped = false;

    KrustI128 asSigned() const { return static_cast<KrustI128>(intBits); }
};

class ConstEvaluator {
public:
    using TypeResolverFn = std::function<TypePtr(TypeExpr *)>;
    using ConstEnsureFn = std::function<bool(const ConstDecl *)>;
    using EnumEnsureFn = std::function<bool(const EnumDecl *)>;

    ConstEvaluator(TypeContext &types, LayoutCalculator &layout, DiagnosticsEngine &diags,
                   ScopeStack &scopes, TypeResolverFn resolveType,
                   ConstEnsureFn ensureConst = {}, EnumEnsureFn ensureEnum = {});

    std::optional<ConstValue> eval(const Expr *e, TypePtr expectedType = nullptr);
    bool fitsInIntType(KrustI128 val, TypePtr intTy, bool wasNegated = false, KrustU128 rawUnsigned = 0) const;

private:
    TypeContext &types_;
    LayoutCalculator &layout_;
    DiagnosticsEngine &diags_;
    ScopeStack &scopes_;
    TypeResolverFn resolveType_;
    ConstEnsureFn ensureConst_;
    EnumEnsureFn ensureEnum_;
};

} // namespace krust
