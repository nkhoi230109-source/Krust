#include "krust/Sema/Layout.h"
#include "krust/Basic/TargetInfo.h"

#include <algorithm>

namespace krust {

LayoutCalculator::LayoutCalculator(TypeContext &types, DiagnosticsEngine &diags)
    : types_(types), diags_(diags) {}

uint64_t LayoutCalculator::alignUp(uint64_t value, uint64_t align) {
    if (align <= 1) return value;
    uint64_t rem = value % align;
    return rem == 0 ? value : value + (align - rem);
}

bool LayoutCalculator::isPowerOfTwo(uint64_t v) {
    return v > 0 && (v & (v - 1)) == 0;
}

uint64_t LayoutCalculator::sizeOf(TypePtr ty, SourceRange useRange) {
    if (!ty) return 0;
    const TargetInfo &ti = types_.target();
    switch (ty->kind) {
        case TypeKind::Error:
        case TypeKind::Unit:
        case TypeKind::Void:
            return 0;
        case TypeKind::Bool:
            return 1;
        case TypeKind::Int:
            return ty->isPtrSized ? ti.pointerSize() : (ty->bitWidth / 8);
        case TypeKind::Float:
            return ty->bitWidth / 8;
        case TypeKind::VaList:
            return ti.vaListSize();
        case TypeKind::Ptr:
        case TypeKind::FnPtr:
            return ti.pointerSize();
        case TypeKind::Array:
            return sizeOf(ty->elemType, useRange) * ty->arrayLen;
        case TypeKind::Enum:
            return ty->enumDecl && ty->enumDecl->resolvedUnderlyingType
                       ? sizeOf(ty->enumDecl->resolvedUnderlyingType, useRange)
                       : 4;
        case TypeKind::Struct:
        case TypeKind::Union: {
            auto lay = computeRecordLayout(ty, useRange);
            return lay ? lay->size : 0;
        }
        case TypeKind::GenericParam:
        case TypeKind::TypeVar:
            return 0;
    }
    return 0;
}

uint64_t LayoutCalculator::alignOf(TypePtr ty, SourceRange useRange) {
    if (!ty) return 1;
    const TargetInfo &ti = types_.target();
    switch (ty->kind) {
        case TypeKind::Error:
        case TypeKind::Unit:
        case TypeKind::Void:
            return 1;
        case TypeKind::Bool:
            return 1;
        case TypeKind::Int:
            return ti.intAlign(ty->isPtrSized ? ti.pointerSize() : (ty->bitWidth / 8));
        case TypeKind::Float:
            return ti.floatAlign(ty->bitWidth / 8);
        case TypeKind::VaList:
            return ti.vaListAlign();
        case TypeKind::Ptr:
        case TypeKind::FnPtr:
            return ti.pointerAlign();
        case TypeKind::Array:
            return alignOf(ty->elemType, useRange);
        case TypeKind::Enum:
            return ty->enumDecl && ty->enumDecl->resolvedUnderlyingType
                       ? alignOf(ty->enumDecl->resolvedUnderlyingType, useRange)
                       : 4;
        case TypeKind::Struct:
        case TypeKind::Union: {
            auto lay = computeRecordLayout(ty, useRange);
            return lay ? lay->align : 1;
        }
        case TypeKind::GenericParam:
        case TypeKind::TypeVar:
            return 1;
    }
    return 1;
}

TypePtr LayoutCalculator::substituteFieldType(TypePtr ty, const std::vector<GenericParam> &params,
                                              const std::vector<GenericArgVal> &args) {
    if (!ty || params.empty() || args.empty()) return ty;
    switch (ty->kind) {
        case TypeKind::GenericParam:
            if (ty->genericParamIndex < args.size() && args[ty->genericParamIndex].isType) {
                return args[ty->genericParamIndex].typeArg;
            }
            return ty;
        case TypeKind::Ptr:
            return types_.getPtrType(substituteFieldType(ty->pointee, params, args), ty->isConstPtr);
        case TypeKind::Array: {
            TypePtr elem = substituteFieldType(ty->elemType, params, args);
            if (!ty->symbolicArrayLen.empty()) {
                for (size_t i = 0; i < params.size() && i < args.size(); ++i) {
                    if (params[i].isConst && params[i].name == ty->symbolicArrayLen && !args[i].isType) {
                        return types_.getArrayType(elem, static_cast<uint64_t>(args[i].constArg.bits));
                    }
                }
                return ty;
            }
            return types_.getArrayType(elem, ty->arrayLen);
        }
        case TypeKind::FnPtr: {
            std::vector<TypePtr> ps;
            ps.reserve(ty->paramTypes.size());
            for (TypePtr p : ty->paramTypes) ps.push_back(substituteFieldType(p, params, args));
            return types_.getFnPtrType(std::move(ps), substituteFieldType(ty->returnType, params, args),
                                       ty->isVariadic, ty->abi);
        }
        case TypeKind::Struct: {
            if (ty->genericArgs.empty()) return ty;
            std::vector<GenericArgVal> subArgs;
            for (const auto &ga : ty->genericArgs) {
                if (ga.isType) {
                    subArgs.push_back(GenericArgVal::fromType(substituteFieldType(ga.typeArg, params, args)));
                } else {
                    subArgs.push_back(ga);
                }
            }
            return types_.getStructType(ty->structDecl, std::move(subArgs));
        }
        case TypeKind::Union: {
            if (ty->genericArgs.empty()) return ty;
            std::vector<GenericArgVal> subArgs;
            for (const auto &ga : ty->genericArgs) {
                if (ga.isType) {
                    subArgs.push_back(GenericArgVal::fromType(substituteFieldType(ga.typeArg, params, args)));
                } else {
                    subArgs.push_back(ga);
                }
            }
            return types_.getUnionType(ty->unionDecl, std::move(subArgs));
        }
        default:
            return ty;
    }
}

std::optional<RecordLayout> LayoutCalculator::computeRecordLayout(TypePtr aggTy, SourceRange useRange) {
    if (!aggTy || !aggTy->isAggregate()) return std::nullopt;
    std::string key = aggTy->mangledName.empty() ? aggTy->nominalName : aggTy->mangledName;
    if (auto it = cache_.find(key); it != cache_.end()) {
        return it->second;
    }
    if (visiting_.count(key)) {
        diags_.error(DiagID::RecursiveType, useRange.isValid() ? useRange : SourceRange{},
                     "recursive type '" + aggTy->toString() + "' has infinite size; use a pointer instead");
        return std::nullopt;
    }
    visiting_.insert(key);
    std::optional<RecordLayout> result;
    if (aggTy->isStruct()) {
        result = computeStructLayout(aggTy->structDecl, aggTy->genericArgs, useRange);
    } else {
        result = computeUnionLayout(aggTy->unionDecl, aggTy->genericArgs, useRange);
    }
    visiting_.erase(key);
    if (result) {
        cache_[key] = *result;
    }
    return result;
}

std::optional<RecordLayout> LayoutCalculator::computeStructLayout(const StructDecl *sd,
                                                                  const std::vector<GenericArgVal> &args,
                                                                  SourceRange useRange) {
    if (!sd) return std::nullopt;
    RecordLayout lay;
    uint64_t offset = 0;
    uint64_t maxAlign = 1;
    bool packed = sd->attrs.isPacked;
    uint64_t packAlign = packed ? std::max<uint64_t>(1, sd->attrs.packedAlign) : 0;

    for (const auto &f : sd->fields) {
        TypePtr fty = substituteFieldType(f.resolvedType, sd->genericParams, args);
        if (!fty || fty->isError() || fty->containsGenericOrUnresolved()) {
            return std::nullopt;
        }
        uint64_t fsize = sizeOf(fty, f.range.isValid() ? f.range : useRange);
        uint64_t falign = alignOf(fty, f.range.isValid() ? f.range : useRange);
        if (packed) {
            falign = std::min(falign, packAlign);
        }
        offset = alignUp(offset, falign);
        lay.fieldOffsets.push_back(offset);
        lay.fieldSizes.push_back(fsize);
        lay.fieldAligns.push_back(falign);
        offset += fsize;
        maxAlign = std::max(maxAlign, falign);
    }

    if (sd->attrs.hasAlign && sd->attrs.alignValue > 0) {
        maxAlign = std::max(maxAlign, sd->attrs.alignValue);
    }
    lay.align = maxAlign;
    lay.size = alignUp(offset, maxAlign);
    return lay;
}

std::optional<RecordLayout> LayoutCalculator::computeUnionLayout(const UnionDecl *ud,
                                                                 const std::vector<GenericArgVal> &args,
                                                                 SourceRange useRange) {
    if (!ud) return std::nullopt;
    RecordLayout lay;
    uint64_t maxSize = 0;
    uint64_t maxAlign = 1;
    bool packed = ud->attrs.isPacked;
    uint64_t packAlign = packed ? std::max<uint64_t>(1, ud->attrs.packedAlign) : 0;

    for (const auto &f : ud->fields) {
        TypePtr fty = substituteFieldType(f.resolvedType, ud->genericParams, args);
        if (!fty || fty->isError() || fty->containsGenericOrUnresolved()) {
            return std::nullopt;
        }
        uint64_t fsize = sizeOf(fty, f.range.isValid() ? f.range : useRange);
        uint64_t falign = alignOf(fty, f.range.isValid() ? f.range : useRange);
        if (packed) {
            falign = std::min(falign, packAlign);
        }
        lay.fieldOffsets.push_back(0);
        lay.fieldSizes.push_back(fsize);
        lay.fieldAligns.push_back(falign);
        maxSize = std::max(maxSize, fsize);
        maxAlign = std::max(maxAlign, falign);
    }

    if (ud->attrs.hasAlign && ud->attrs.alignValue > 0) {
        maxAlign = std::max(maxAlign, ud->attrs.alignValue);
    }
    lay.align = maxAlign;
    lay.size = alignUp(maxSize, maxAlign);
    return lay;
}

} // namespace krust
