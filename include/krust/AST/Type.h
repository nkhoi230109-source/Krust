#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace krust {

struct StructDecl;
struct UnionDecl;
struct EnumDecl;
class TargetInfo;

__extension__ using KrustU128 = unsigned __int128;
__extension__ using KrustI128 = __int128;

enum class TypeKind {
    Error,
    Unit,
    Void,
    Bool,
    Int,
    Float,
    VaList,
    Ptr,
    Array,
    FnPtr,
    Struct,
    Union,
    Enum,
    GenericParam, // Type param inside uninstantiated generic declaration
    TypeVar,      // Inference variable inside local function body unification
};

enum class TypeVarKind {
    Any,
    Int,
    Float,
    Ptr,
};

enum class AbiKind {
    Krust,
    C,
};

struct Type;
using TypePtr = const Type *;

struct ConstGenericVal {
    KrustU128 bits = 0;
    TypePtr type = nullptr; // integer/bool type of the const generic

    bool operator==(const ConstGenericVal &o) const {
        return bits == o.bits && type == o.type;
    }
};

struct GenericArgVal {
    bool isType = true;
    TypePtr typeArg = nullptr;
    ConstGenericVal constArg;

    static GenericArgVal fromType(TypePtr t) {
        GenericArgVal g;
        g.isType = true;
        g.typeArg = t;
        return g;
    }
    static GenericArgVal fromConst(KrustU128 bits, TypePtr t) {
        GenericArgVal g;
        g.isType = false;
        g.constArg = {bits, t};
        return g;
    }
    bool operator==(const GenericArgVal &o) const {
        if (isType != o.isType) return false;
        return isType ? (typeArg == o.typeArg) : (constArg == o.constArg);
    }
};

struct Type {
    TypeKind kind = TypeKind::Error;

    // Int
    uint16_t bitWidth = 0;
    bool isSigned = false;
    bool isPtrSized = false; // isize / usize

    // Ptr
    TypePtr pointee = nullptr;
    bool isConstPtr = false;

    // Array
    TypePtr elemType = nullptr;
    uint64_t arrayLen = 0;
    std::string symbolicArrayLen; // non-empty inside uninstantiated generic body

    // FnPtr
    std::vector<TypePtr> paramTypes;
    TypePtr returnType = nullptr;
    bool isVariadic = false;
    AbiKind abi = AbiKind::Krust;

    // Struct / Union / Enum
    std::string nominalName;
    const StructDecl *structDecl = nullptr;
    const UnionDecl *unionDecl = nullptr;
    const EnumDecl *enumDecl = nullptr;
    std::vector<GenericArgVal> genericArgs; // concrete args for generic struct/union instantiation
    std::string mangledName;                // unique key for struct/union instantiation

    // GenericParam
    uint32_t genericParamIndex = 0;

    // TypeVar
    uint32_t typeVarID = 0;
    TypeVarKind typeVarKind = TypeVarKind::Any;

    // Predicates
    bool isError() const { return kind == TypeKind::Error; }
    bool isUnit() const { return kind == TypeKind::Unit; }
    bool isVoid() const { return kind == TypeKind::Void; }
    bool isBool() const { return kind == TypeKind::Bool; }
    bool isInt() const { return kind == TypeKind::Int; }
    bool isFloat() const { return kind == TypeKind::Float; }
    bool isNumeric() const { return isInt() || isFloat(); }
    bool isVaList() const { return kind == TypeKind::VaList; }
    bool isPtr() const { return kind == TypeKind::Ptr; }
    bool isVoidPtr() const { return isPtr() && pointee && pointee->isVoid(); }
    bool isArray() const { return kind == TypeKind::Array; }
    bool isFnPtr() const { return kind == TypeKind::FnPtr; }
    bool isStruct() const { return kind == TypeKind::Struct; }
    bool isUnion() const { return kind == TypeKind::Union; }
    bool isEnum() const { return kind == TypeKind::Enum; }
    bool isAggregate() const { return isStruct() || isUnion(); }
    bool isOpaqueAggregate() const;
    bool isGenericParam() const { return kind == TypeKind::GenericParam; }
    bool isTypeVar() const { return kind == TypeKind::TypeVar; }

    bool containsGenericOrUnresolved() const;
    bool containsTypeVar() const;
    std::string toString() const;
    std::string mangle() const;
};

// Concrete resolved layout for a struct or union
struct RecordLayout {
    uint64_t size = 0;
    uint64_t align = 1;
    std::vector<uint64_t> fieldOffsets;
    std::vector<uint64_t> fieldSizes;
    std::vector<uint64_t> fieldAligns;
};

class TypeContext {
public:
    explicit TypeContext(const TargetInfo &target);

    const TargetInfo &target() const { return target_; }

    TypePtr errorTy() const { return errorTy_; }
    TypePtr unitTy() const { return unitTy_; }
    TypePtr voidTy() const { return voidTy_; }
    TypePtr boolTy() const { return boolTy_; }
    TypePtr vaListTy() const { return vaListTy_; }

    TypePtr i8Ty() const { return i8Ty_; }
    TypePtr i16Ty() const { return i16Ty_; }
    TypePtr i32Ty() const { return i32Ty_; }
    TypePtr i64Ty() const { return i64Ty_; }
    TypePtr i128Ty() const { return i128Ty_; }
    TypePtr isizeTy() const { return isizeTy_; }

    TypePtr u8Ty() const { return u8Ty_; }
    TypePtr u16Ty() const { return u16Ty_; }
    TypePtr u32Ty() const { return u32Ty_; }
    TypePtr u64Ty() const { return u64Ty_; }
    TypePtr u128Ty() const { return u128Ty_; }
    TypePtr usizeTy() const { return usizeTy_; }

    TypePtr f32Ty() const { return f32Ty_; }
    TypePtr f64Ty() const { return f64Ty_; }

    TypePtr lookupPrimitive(const std::string &name) const;
    TypePtr getPtrType(TypePtr pointee, bool isConst);
    TypePtr getArrayType(TypePtr elem, uint64_t len);
    TypePtr getSymbolicArrayType(TypePtr elem, const std::string &symLen);
    TypePtr getFnPtrType(std::vector<TypePtr> params, TypePtr ret, bool isVariadic, AbiKind abi);
    TypePtr getStructType(const StructDecl *decl, std::vector<GenericArgVal> args = {});
    TypePtr getUnionType(const UnionDecl *decl, std::vector<GenericArgVal> args = {});
    TypePtr getEnumType(const EnumDecl *decl);
    TypePtr getGenericParamType(std::string name, uint32_t index);
    TypePtr freshTypeVar(TypeVarKind kind);

    // Exact type equality (with interning, pointers are unique for canonical types)
    static bool equals(TypePtr a, TypePtr b);

    // Safe implicit coercion check (e.g., *T -> const *T)
    static bool isImplicitlyConvertible(TypePtr from, TypePtr to);

    // Build deterministic mangled name for generic instance
    static std::string mangleGenericInstance(const std::string &baseName,
                                             const std::vector<GenericArgVal> &args);

private:
    Type *allocType();

    const TargetInfo &target_;
    std::vector<std::unique_ptr<Type>> owned_;

    TypePtr errorTy_ = nullptr;
    TypePtr unitTy_ = nullptr;
    TypePtr voidTy_ = nullptr;
    TypePtr boolTy_ = nullptr;
    TypePtr vaListTy_ = nullptr;
    TypePtr i8Ty_ = nullptr, i16Ty_ = nullptr, i32Ty_ = nullptr, i64Ty_ = nullptr, i128Ty_ = nullptr, isizeTy_ = nullptr;
    TypePtr u8Ty_ = nullptr, u16Ty_ = nullptr, u32Ty_ = nullptr, u64Ty_ = nullptr, u128Ty_ = nullptr, usizeTy_ = nullptr;
    TypePtr f32Ty_ = nullptr, f64Ty_ = nullptr;

    std::unordered_map<std::string, TypePtr> cache_;
    uint32_t nextTypeVarID_ = 0;
};

} // namespace krust
