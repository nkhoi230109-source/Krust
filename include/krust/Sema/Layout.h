#pragma once

#include "krust/AST/AST.h"
#include "krust/AST/Type.h"
#include "krust/Basic/Diagnostic.h"

#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace krust {

class LayoutCalculator {
public:
    LayoutCalculator(TypeContext &types, DiagnosticsEngine &diags);

    uint64_t sizeOf(TypePtr ty, SourceRange useRange = {});
    uint64_t alignOf(TypePtr ty, SourceRange useRange = {});
    std::optional<RecordLayout> computeRecordLayout(TypePtr aggTy, SourceRange useRange = {});
    bool findFieldOffset(TypePtr aggTy, const std::string &name, uint64_t &outOffset,
                         SourceRange useRange = {});
    TypePtr substituteFieldType(TypePtr ty, const std::vector<GenericParam> &params,
                                const std::vector<GenericArgVal> &args);

    static uint64_t alignUp(uint64_t value, uint64_t align);
    static bool isPowerOfTwo(uint64_t v);

private:
    std::optional<RecordLayout> computeStructLayout(const StructDecl *sd,
                                                    const std::vector<GenericArgVal> &args,
                                                    SourceRange useRange);
    std::optional<RecordLayout> computeUnionLayout(const UnionDecl *ud,
                                                   const std::vector<GenericArgVal> &args,
                                                   SourceRange useRange);

    TypeContext &types_;
    DiagnosticsEngine &diags_;
    std::unordered_map<TypePtr, RecordLayout> cache_;
    std::unordered_set<TypePtr> visiting_;
};

} // namespace krust
