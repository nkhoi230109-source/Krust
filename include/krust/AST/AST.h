#pragma once

#include "krust/AST/Type.h"
#include "krust/Basic/SourceLocation.h"
#include "krust/Basic/TokenKinds.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace krust {

// ---------------------------------------------------------------------------
// Attributes
// ---------------------------------------------------------------------------

struct AttrArg {
    std::string ident;
    bool hasValue = false;
    bool isString = false;
    bool isInt = false;
    std::string strVal;
    KrustU128 intVal = 0;
    std::vector<AttrArg> nested;
};

struct Attribute {
    std::string name;
    SourceRange range;
    bool hasEqValue = false;
    bool eqIsString = false;
    std::string eqStrVal;
    KrustU128 eqIntVal = 0;
    std::vector<AttrArg> args;
};

struct DeclAttrs {
    bool reprC = false;
    bool hasAlign = false;
    uint64_t alignValue = 0;
    bool isPacked = false;
    uint64_t packedAlign = 1; // 1 for #[packed], N for #[packed(N)]
    bool isLocal = false;
    bool isThreadLocal = false;
    bool isInline = false;
    bool isNoInline = false;
    std::vector<std::string> linkLibs;
    std::optional<std::string> exportName;
};

// ---------------------------------------------------------------------------
// Forward declarations
// ---------------------------------------------------------------------------

struct TypeExpr;
struct GenericArg;
struct Expr;
struct Stmt;
struct Pattern;
struct Decl;
struct VarDecl;
struct FieldDecl;
struct EnumVariantDecl;
struct FnDecl;
struct MethodDecl;
struct StructDecl;
struct UnionDecl;
struct EnumDecl;
struct TypeAliasDecl;
struct ConstDecl;
struct StaticDecl;
struct ImplBlock;
struct ExternBlock;
struct ImportDecl;
struct BlockExpr;

// ---------------------------------------------------------------------------
// Generic parameters & arguments
// ---------------------------------------------------------------------------

struct GenericParam {
    bool isConst = false;
    std::string name;
    SourceRange range;
    TypeExpr *constType = nullptr; // when isConst
    TypePtr resolvedConstType = nullptr;
};

struct GenericArg {
    bool isConst = false;
    SourceRange range;
    TypeExpr *typeArg = nullptr;
    Expr *constExpr = nullptr;
    // Resolved
    TypePtr resolvedType = nullptr;
    bool hasResolvedConst = false;
    KrustU128 resolvedConstVal = 0;
    TypePtr resolvedConstType = nullptr;
};

// ---------------------------------------------------------------------------
// Type syntax nodes
// ---------------------------------------------------------------------------

enum class TypeExprKind {
    Unit,
    Named,      // path + optional generic args (includes primitives, Self, va_list, void)
    Ptr,        // *T
    ConstPtr,   // const *T
    Array,      // [T; expr]
    FnPtr,      // [extern "C"] fn(T1, T2, ...) -> R
};

struct PathSegment {
    std::string name;
    SourceRange range;
    std::vector<GenericArg> genericArgs;
};

struct TypeExpr {
    TypeExprKind kind = TypeExprKind::Unit;
    SourceRange range;

    // Named
    std::vector<PathSegment> path;
    // Ptr / ConstPtr
    TypeExpr *pointee = nullptr;
    // Array
    TypeExpr *elemType = nullptr;
    Expr *arrayLen = nullptr;
    // FnPtr
    AbiKind abi = AbiKind::Krust;
    std::vector<TypeExpr *> paramTypes;
    bool isVariadic = false;
    TypeExpr *retType = nullptr;

    // Resolved by Sema
    TypePtr resolvedType = nullptr;
};

// ---------------------------------------------------------------------------
// Patterns (for match)
// ---------------------------------------------------------------------------

enum class PatternKind {
    Wildcard,   // _
    Int,        // [-]int
    IntRange,   // [-]int .. [=] [-]int
    Byte,       // b'a'
    ByteRange,  // b'a' .. [=] b'z'
    Bool,       // true / false
    EnumPath,   // Enum::Variant
    Or,         // p1 | p2
};

struct Pattern {
    PatternKind kind = PatternKind::Wildcard;
    SourceRange range;

    KrustI128 intStart = 0;
    KrustI128 intEnd = 0;
    bool isInclusive = false;
    bool boolVal = false;
    std::string enumName;
    std::string variantName;
    std::vector<Pattern *> alternatives;

    // Resolved by Sema
    const EnumDecl *resolvedEnum = nullptr;
    uint32_t resolvedVariantIndex = 0;
    KrustI128 resolvedDiscriminant = 0;
};

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

enum class ExprKind {
    IntLit,
    FloatLit,
    BoolLit,
    ByteLit,
    CStringLit,
    Null,           // null or null::<T>()
    Path,           // x, Enum::Variant, Foo::<T>::bar
    Unary,          // -x, !x, *x, &x
    Binary,         // x + y, x = y, x += y, ...
    Cast,           // x as T
    Call,           // callee(args...)
    Member,         // base.field or base->field
    MethodCall,     // base.method::<...>(args...) or base->method::<...>(args...)
    Index,          // base[idx]
    StructInit,     // Name::<...>{ field: expr, ... }
    ArrayInit,      // [a, b, c]
    ArrayRepeat,    // [val; count]
    SizeOf,         // sizeof(T) or sizeof(expr)
    AlignOf,        // alignof(T) or alignof(expr)
    OffsetOf,       // offsetof(Type, field)
    VaStart,        // va_start(&ap, last)
    VaArg,          // va_arg::<T>(&ap)
    VaCopy,         // va_copy(&dst, &src)
    VaEnd,          // va_end(&ap)
    Block,          // { stmts; tail? }
    If,             // if cond { ... } else { ... }
    While,          // while cond { ... }
    Loop,           // loop { ... }
    Match,          // match scrutinee { pat => expr, ... }
    Paren,          // (expr)
};

enum class BuiltinMethodKind {
    None,
    PtrOffset,
};

enum class BindingKind {
    None,
    Local,      // VarDecl*
    Param,      // ParamDecl*
    Static,     // StaticDecl*
    Const,      // ConstDecl*
    Function,   // FnDecl*
    Method,     // MethodDecl* (static associated function)
    EnumVariant,// EnumDecl* + variantIndex
    ConstGeneric,// constant generic parameter value
};

struct FieldInit {
    std::string name;
    SourceRange range;
    Expr *value = nullptr;
    uint32_t resolvedFieldIdx = 0;
    std::vector<uint32_t> resolvedFieldPath; // populated when targeting nested anonymous aggregate field
};

struct MatchArm {
    Pattern *pattern = nullptr;
    Expr *body = nullptr;
    SourceRange range;
};

struct Expr {
    ExprKind kind = ExprKind::IntLit;
    SourceRange range;

    // Literals
    KrustU128 intVal = 0;
    double floatVal = 0.0;
    bool boolVal = false;
    uint8_t byteVal = 0;
    std::string strVal;     // decoded C string or identifier
    std::string numSuffix;

    // Null
    std::vector<GenericArg> genericArgs; // null::<T>(), va_arg::<T>()

    // Path
    std::vector<PathSegment> path;

    // Unary / Binary / Cast
    TokenKind op = TokenKind::Invalid;
    Expr *lhs = nullptr;
    Expr *rhs = nullptr;
    TypeExpr *castType = nullptr;

    // Call / MethodCall
    Expr *callee = nullptr;
    std::vector<Expr *> args;
    std::string memberName;
    SourceRange memberRange;
    bool isArrow = false;

    // StructInit
    std::vector<FieldInit> fieldInits;

    // ArrayInit / ArrayRepeat
    std::vector<Expr *> elements;
    Expr *repeatCount = nullptr;

    // SizeOf / AlignOf / OffsetOf
    TypeExpr *queryType = nullptr;
    Expr *queryExpr = nullptr; // ambiguous single-ident parsed in queryExpr/queryType resolved by Sema
    bool queryIsType = false;
    std::string offsetofField;

    // Block
    std::vector<Stmt *> stmts;
    Expr *tailExpr = nullptr;

    // If / While / Loop
    Expr *cond = nullptr;
    Expr *thenBranch = nullptr;
    Expr *elseBranch = nullptr;

    // Match
    Expr *scrutinee = nullptr;
    std::vector<MatchArm> arms;

    // --- Semantic annotations populated by Sema ---
    TypePtr resolvedType = nullptr;
    bool isLValue = false;
    bool isConstLValue = false;

    BindingKind bindingKind = BindingKind::None;
    const void *resolvedDecl = nullptr;
    uint32_t resolvedIndex = 0;          // field idx or enum variant idx
    std::vector<uint32_t> resolvedIndexPath; // full path for flattened anonymous aggregate field
    bool isFieldCall = false;            // obj.cb(args) / ptr->cb(args) invoking a FnPtr field
    TypePtr resolvedFieldFnType = nullptr;
    BuiltinMethodKind builtinMethod = BuiltinMethodKind::None;
    std::string resolvedCalleeSymbol;    // mangled symbol for monomorphized fn/method
    const FnDecl *resolvedFnInst = nullptr;
    const MethodDecl *resolvedMethodInst = nullptr;
    TypePtr resolvedAggregateType = nullptr; // for StructInit / SizeOf / AlignOf / OffsetOf
    uint64_t resolvedConstOffset = 0;        // for offsetof / sizeof / alignof
    bool resolvedConstBool = false;
    KrustU128 resolvedConstGenericVal = 0;
    bool resolvedIsVariadicCall = false;
    uint32_t resolvedFixedParamCount = 0;
    bool resolvedHasImplicitConstConv = false;
    uint64_t resolvedAccessAlign = 0; // non-zero when accessing a field/element (respects #[packed])
};

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

enum class StmtKind {
    Let,
    Return,
    Break,
    Continue,
    Expr,
    ConstItem,
    Empty,
};

struct Stmt {
    StmtKind kind = StmtKind::Empty;
    SourceRange range;

    // Let
    bool isWildcard = false;
    std::string varName;
    SourceRange nameRange;
    TypeExpr *varType = nullptr;
    Expr *initExpr = nullptr;
    // Resolved
    TypePtr resolvedVarType = nullptr;
    bool used = false;
    bool isUninitialized = false;

    // Return / Break / Expr
    Expr *expr = nullptr;
    bool hasSemi = false;

    // ConstItem
    ConstDecl *constDecl = nullptr;
};

// ---------------------------------------------------------------------------
// Declarations
// ---------------------------------------------------------------------------

struct ParamDecl {
    std::string name;
    SourceRange range;
    TypeExpr *type = nullptr;
    TypePtr resolvedType = nullptr;
    bool isSelfValue = false;
    bool isSelfPtr = false;
};

enum class DeclKind {
    Import,
    Struct,
    Union,
    Enum,
    TypeAlias,
    Const,
    Static,
    Function,
    Impl,
    ExternBlock,
};

struct FieldDecl {
    std::vector<Attribute> attrs;
    DeclAttrs parsedAttrs;
    std::string name;
    SourceRange range;
    TypeExpr *type = nullptr;
    TypePtr resolvedType = nullptr;
    bool isAnonymous = false;
    StructDecl *anonStruct = nullptr;
    UnionDecl *anonUnion = nullptr;
};

struct EnumVariantDecl {
    std::string name;
    SourceRange range;
    Expr *valueExpr = nullptr;
    KrustI128 resolvedValue = 0;
};

struct StructDecl {
    std::vector<Attribute> rawAttrs;
    DeclAttrs attrs;
    std::string name;
    SourceRange range;
    SourceRange nameRange;
    std::vector<GenericParam> genericParams;
    std::vector<FieldDecl> fields;
    bool isOpaque = false;
    bool isAnonymous = false;
    bool isGeneric() const { return !genericParams.empty(); }
    // Resolved for non-generic structs
    RecordLayout layout;
    bool layoutComputed = false;
    TypePtr resolvedType = nullptr;
};

struct UnionDecl {
    std::vector<Attribute> rawAttrs;
    DeclAttrs attrs;
    std::string name;
    SourceRange range;
    SourceRange nameRange;
    std::vector<GenericParam> genericParams;
    std::vector<FieldDecl> fields;
    bool isOpaque = false;
    bool isAnonymous = false;
    bool isGeneric() const { return !genericParams.empty(); }
    RecordLayout layout;
    bool layoutComputed = false;
    TypePtr resolvedType = nullptr;
};

struct EnumDecl {
    std::vector<Attribute> rawAttrs;
    DeclAttrs attrs;
    std::string name;
    SourceRange range;
    SourceRange nameRange;
    TypeExpr *underlyingType = nullptr;
    TypePtr resolvedUnderlyingType = nullptr;
    std::vector<EnumVariantDecl> variants;
    bool evaluated = false;
    TypePtr resolvedType = nullptr;
};

struct TypeAliasDecl {
    std::vector<Attribute> rawAttrs;
    DeclAttrs attrs;
    std::string name;
    SourceRange range;
    SourceRange nameRange;
    std::vector<GenericParam> genericParams;
    TypeExpr *targetType = nullptr;
    TypePtr resolvedType = nullptr;
};

struct ConstDecl {
    std::vector<Attribute> rawAttrs;
    DeclAttrs attrs;
    std::string name;
    SourceRange range;
    SourceRange nameRange;
    TypeExpr *type = nullptr;
    Expr *valueExpr = nullptr;
    TypePtr resolvedType = nullptr;
    KrustU128 resolvedIntVal = 0;
    double resolvedFloatVal = 0.0;
    bool resolvedBoolVal = false;
    bool evaluated = false;
};

struct StaticDecl {
    enum class StaticConstKind : uint8_t {
        None,
        Int,
        Float,
        Bool,
    };

    std::vector<Attribute> rawAttrs;
    DeclAttrs attrs;
    std::string name;
    SourceRange range;
    SourceRange nameRange;
    TypeExpr *type = nullptr;
    Expr *initExpr = nullptr; // nullptr for extern static
    bool isExtern = false;
    AbiKind abi = AbiKind::Krust;
    TypePtr resolvedType = nullptr;
    std::string symbolName;
    bool isImported = false;
    FileID sourceFileID = kInvalidFileID;
    // Evaluated constant initializer populated by Sema
    StaticConstKind constInitKind = StaticConstKind::None;
    KrustU128 constInitIntBits = 0;
    double constInitFloatVal = 0.0;
    bool constInitBoolVal = false;
};

struct FnDecl {
    std::vector<Attribute> rawAttrs;
    DeclAttrs attrs;
    std::string name;
    SourceRange range;
    SourceRange nameRange;
    AbiKind abi = AbiKind::Krust;
    bool isExtern = false;
    bool isVariadic = false;
    bool isImported = false;
    bool isMonomorphized = false;
    FileID sourceFileID = kInvalidFileID;
    std::vector<GenericParam> genericParams;
    std::vector<ParamDecl> params;
    TypeExpr *retType = nullptr;
    Expr *body = nullptr; // ExprKind::Block

    bool isGeneric() const { return !genericParams.empty(); }

    // Resolved
    TypePtr resolvedRetType = nullptr;
    TypePtr resolvedFnType = nullptr;
    std::string symbolName;
};

enum class ReceiverKind {
    None,
    SelfValue, // self
    SelfPtr,   // *self
};

struct MethodDecl {
    std::vector<Attribute> rawAttrs;
    DeclAttrs attrs;
    std::string name;
    SourceRange range;
    SourceRange nameRange;
    std::vector<GenericParam> genericParams;
    ReceiverKind receiver = ReceiverKind::None;
    SourceRange receiverRange;
    std::vector<ParamDecl> params; // excludes receiver
    bool isVariadic = false;
    TypeExpr *retType = nullptr;
    Expr *body = nullptr;

    bool isGeneric() const { return !genericParams.empty(); }
    bool isMonomorphized = false;
    bool isImported = false;
    FileID sourceFileID = kInvalidFileID;

    // Back-link to owning impl/struct
    const StructDecl *ownerStruct = nullptr;
    TypePtr ownerSelfType = nullptr;
    std::vector<GenericArgVal> ownerGenericArgs;

    // Resolved
    TypePtr resolvedRetType = nullptr;
    TypePtr resolvedFnType = nullptr;
    std::string symbolName;
};

struct ImplBlock {
    std::vector<Attribute> rawAttrs;
    SourceRange range;
    std::vector<GenericParam> genericParams;
    TypeExpr *targetType = nullptr;
    std::vector<MethodDecl *> methods;
    // Resolved
    const StructDecl *resolvedStruct = nullptr;
    TypePtr resolvedSelfType = nullptr;
};

struct ExternBlock {
    std::vector<Attribute> rawAttrs;
    DeclAttrs attrs;
    SourceRange range;
    AbiKind abi = AbiKind::C;
    std::vector<StaticDecl *> statics;
    std::vector<FnDecl *> functions;
};

struct ImportDecl {
    std::vector<Attribute> rawAttrs;
    SourceRange range;
    std::string path;
    SourceRange pathRange;
    FileID resolvedFileID = kInvalidFileID;
};

struct Decl {
    DeclKind kind = DeclKind::Function;
    SourceRange range;
    FileID sourceFileID = kInvalidFileID;
    bool isImported = false;

    ImportDecl *importDecl = nullptr;
    StructDecl *structDecl = nullptr;
    UnionDecl *unionDecl = nullptr;
    EnumDecl *enumDecl = nullptr;
    TypeAliasDecl *typeAliasDecl = nullptr;
    ConstDecl *constDecl = nullptr;
    StaticDecl *staticDecl = nullptr;
    FnDecl *fnDecl = nullptr;
    ImplBlock *implBlock = nullptr;
    ExternBlock *externBlock = nullptr;
};

struct TranslationUnit {
    FileID mainFileID = kInvalidFileID;
    std::vector<Decl *> decls;
    std::vector<std::string> linkLibs;      // aggregated from #[link("...")]
    std::vector<std::string> importedFiles; // canonical paths of transitively imported .kr files

    // Populated by Sema Monomorphizer
    std::vector<FnDecl *> instantiatedFns;
    std::vector<MethodDecl *> instantiatedMethods;
    std::vector<TypePtr> instantiatedAggregates; // concrete generic structs/unions
};

} // namespace krust
