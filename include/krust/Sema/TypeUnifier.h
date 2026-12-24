#pragma once

#include "krust/AST/Type.h"

#include <unordered_map>
#include <vector>

namespace krust {

// Local constraint-based unification engine (strictly scoped to one function body).
// Supports ?Int, ?Float, ?Ptr, and ?Any inference variables without behavioral inference.
class TypeUnifier {
public:
    explicit TypeUnifier(TypeContext &types) : types_(types) {}

    TypePtr resolve(TypePtr t) const;
    TypePtr resolveDeep(TypePtr t) const;

    // Exact unification (returns false on mismatch)
    bool unify(TypePtr a, TypePtr b);

    // Directed assignment/argument unification allowing safe *T -> const *T
    bool unifyAssignable(TypePtr from, TypePtr to);

    // Default unconstrained ?Int -> i32, ?Float -> f64
    void finalizeDefaults();
    TypePtr resolveFinal(TypePtr t) const;

    // Check if type still contains an unresolved non-numeric type variable
    bool hasUnresolvedVar(TypePtr t) const;

private:
    void bind(uint32_t varID, TypePtr t);
    bool occursIn(uint32_t varID, TypePtr t) const;
    bool bindVar(TypePtr var, TypePtr other);

    TypeContext &types_;
    std::unordered_map<uint32_t, TypePtr> bindings_;
};

} // namespace krust
