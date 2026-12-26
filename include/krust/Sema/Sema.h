#pragma once

#include "krust/AST/AST.h"
#include "krust/AST/ASTContext.h"
#include "krust/Basic/Diagnostic.h"
#include "krust/Basic/SourceManager.h"
#include "krust/Sema/ConstEval.h"
#include "krust/Sema/Layout.h"
#include "krust/Sema/Monomorphizer.h"
#include "krust/Sema/Scope.h"
#include "krust/Sema/TypeUnifier.h"

#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace krust {

struct ImplMethodEntry {
    const ImplBlock *impl = nullptr;
    MethodDecl *method = nullptr;
};

class Sema {
public:
    Sema(ASTContext &ctx, SourceManager &sm, DiagnosticsEngine &diags);

    bool analyze(TranslationUnit *tu);
    void setImportPaths(std::vector<std::string> paths) { importPaths_ = std::move(paths); }

    LayoutCalculator &layout() { return layout_; }
    const LayoutCalculator &layout() const { return layout_; }

private:
    struct PendingGenericCall {
        Expr *expr = nullptr;
        bool isMethod = false;
        const FnDecl *fnTemplate = nullptr;
        const MethodDecl *methodTemplate = nullptr;
        TypePtr ownerSelfType = nullptr;
        std::vector<GenericArgVal> ownerArgs;
        std::vector<TypePtr> argTypeVars; // may contain TypeVars until finalizeDefaults
        std::vector<bool> argIsConst;
        std::vector<GenericArgVal> constArgs;
    };

    struct FnContext {
        TypePtr returnType = nullptr;
        bool isVariadic = false;
        std::string lastFixedParamName;
        int loopDepth = 0;
        std::vector<TypePtr> loopBreakTypes; // stack of break type vars for 'loop'
        bool isGenericBody = false;
        bool isMethod = false;
        const StructDecl *ownerStruct = nullptr;
        TypePtr ownerSelfType = nullptr;
        std::unique_ptr<TypeUnifier> unifier;
        std::vector<PendingGenericCall> pendingCalls;
        std::vector<Expr *> typedExprs;   // patched after finalizeDefaults
        std::vector<Stmt *> typedStmts;   // patched after finalizeDefaults
        std::vector<Stmt *> localLets;    // for unused warning check
    };

    // Import handling
    void resolveImports(TranslationUnit *tu);
    void loadImportedFile(const std::string &importPath, FileID fromFile, SourceRange range,
                          TranslationUnit *tu);

    // Attributes
    DeclAttrs processAttrs(const std::vector<Attribute> &raw, const char *targetKind,
                           bool allowRepr, bool allowLink, bool allowLocal, bool allowTLS,
                           bool allowExport, bool allowInline);

    // Pass 1 & 2
    void collectTopLevelDecls(TranslationUnit *tu);
    void resolveTypeAlias(TypeAliasDecl *ta);
    void resolveEnumDecl(EnumDecl *ed);
    void resolveAggregateHeaders(TranslationUnit *tu);
    void resolveRecordFields(std::vector<FieldDecl> &fields, const std::string &ownerName,
                             bool isStruct, const std::vector<GenericParam> &genericParams,
                             std::unordered_set<std::string> &seenNames);
    void resolveStaticAndConstHeaders(TranslationUnit *tu);
    void resolveFnAndImplHeaders(TranslationUnit *tu);
    void computeLayoutsAndConsts(TranslationUnit *tu);
    bool checkConstFits(const ConstDecl *cd, const ConstValue &val);
    bool evalConstDecl(ConstDecl *cd, ConstEvaluator &ev);
    bool evalEnumDecl(EnumDecl *ed, ConstEvaluator &ev);
    void validateMainFn(const FnDecl *fn);

    // Type resolution
    TypePtr resolveTypeExpr(TypeExpr *te);
    bool resolveGenericArgsForParams(const std::vector<GenericParam> &params,
                                     std::vector<GenericArg> &args,
                                     std::vector<GenericArgVal> &out,
                                     SourceRange useRange);
    TypePtr substituteType(TypePtr ty, const std::vector<GenericParam> &params,
                           const std::vector<GenericArgVal> &args);
    TypePtr resolveStructOrUnionType(const std::string &name, std::vector<GenericArg> &gargs,
                                     SourceRange range);
    void checkNoVoidValue(TypePtr ty, SourceRange range, const char *what);

    // Generic lookup helpers
    const MethodDecl *findMethod(const StructDecl *sd, const std::string &name,
                                 const ImplBlock **outImpl = nullptr) const;
    FnDecl *instantiateFunction(const FnDecl *tmpl, const std::vector<GenericArgVal> &args,
                                SourceRange useRange);
    MethodDecl *instantiateMethod(const MethodDecl *tmpl, TypePtr ownerSelfTy,
                                  const std::vector<GenericArgVal> &ownerArgs,
                                  const std::vector<GenericArgVal> &methodArgs,
                                  SourceRange useRange);
    void processMonomorphizationQueue(TranslationUnit *tu);

    // Body checking
    void checkFnBody(FnDecl *fn, const std::vector<GenericParam> *extraParams = nullptr,
                     const std::vector<GenericArgVal> *extraArgs = nullptr);
    void checkMethodBody(MethodDecl *m, const std::vector<GenericParam> *allParams = nullptr,
                         const std::vector<GenericArgVal> *allArgs = nullptr);
    void finalizeCurrentFn();

    TypePtr checkBlock(Expr *blk, TypePtr expectedType, bool pushNewScope);
    void checkStmt(Stmt *s);
    TypePtr checkExpr(Expr *e, TypePtr expectedType = nullptr);
    TypePtr checkPathExpr(Expr *e, TypePtr expectedType);
    TypePtr checkUnaryExpr(Expr *e, TypePtr expectedType);
    TypePtr checkBinaryExpr(Expr *e, TypePtr expectedType);
    TypePtr checkCastExpr(Expr *e);
    TypePtr checkCallExpr(Expr *e, TypePtr expectedType);
    TypePtr checkMemberExpr(Expr *e);
    TypePtr checkMethodCallExpr(Expr *e, TypePtr expectedType);
    TypePtr checkIndexExpr(Expr *e);
    TypePtr checkStructInitExpr(Expr *e, TypePtr expectedType);
    TypePtr checkArrayInitExpr(Expr *e, TypePtr expectedType);
    TypePtr checkArrayRepeatExpr(Expr *e, TypePtr expectedType);
    TypePtr checkSizeOrAlignOfExpr(Expr *e);
    TypePtr checkOffsetOfExpr(Expr *e);
    TypePtr checkVaIntrinsicExpr(Expr *e);
    TypePtr checkIfExpr(Expr *e, TypePtr expectedType);
    TypePtr checkWhileExpr(Expr *e);
    TypePtr checkLoopExpr(Expr *e);
    TypePtr checkMatchExpr(Expr *e, TypePtr expectedType);
    void checkMatchPattern(Pattern *pat, TypePtr scrutTy);
    void checkMatchExhaustiveness(const Expr *matchExpr, TypePtr scrutTy);

    bool isExplicitCastValid(TypePtr from, TypePtr to) const;
    TypePtr lookupFieldPath(TypePtr aggTy, const std::string &name,
                            std::vector<uint32_t> &outPath, bool &found) const;
    TypePtr lookupFieldType(TypePtr aggTy, const std::string &name, uint32_t &outIdx,
                            bool &found) const;

    ASTContext &ctx_;
    SourceManager &sm_;
    DiagnosticsEngine &diags_;
    LayoutCalculator layout_;
    ScopeStack scopes_;
    Monomorphizer mono_;

    std::unordered_set<std::string> importedPaths_;
    std::vector<std::string> importStack_;
    std::vector<std::string> importPaths_;

    std::unordered_map<std::string, StructDecl *> structs_;
    std::unordered_map<std::string, UnionDecl *> unions_;
    std::unordered_map<std::string, EnumDecl *> enums_;
    std::unordered_map<std::string, TypeAliasDecl *> typeAliases_;
    std::unordered_set<std::string> resolvingAliases_;
    std::unordered_set<const ConstDecl *> evaluatingConsts_;
    std::unordered_set<const EnumDecl *> evaluatingEnums_;
    std::unordered_map<const StructDecl *, std::vector<ImplMethodEntry>> implMethods_;
    std::vector<ImplBlock *> allImpls_;
    std::vector<StaticDecl *> allStatics_;
    std::vector<ConstDecl *> allConsts_;
    std::vector<FnDecl *> allFns_;
    std::vector<FnDecl *> allExternFns_;
    std::unordered_map<std::string, FnDecl *> fnMap_;

    void checkNotArrayInCAbi(TypePtr ty, SourceRange range);
    void checkRedeclarations();
    std::vector<std::pair<FnDecl *, FnDecl *>> externFnRedecls_;             // {first, later}
    std::vector<std::pair<StaticDecl *, StaticDecl *>> externStaticRedecls_; // {first, later}
    bool initsShareOneUnionMember(TypePtr unionTy, const Expr *e);
    void checkStaticInit(StaticDecl *sd, ConstEvaluator &ev);
    void foldStaticInit(Expr *e, TypePtr ty, ConstEvaluator &ev);
    void checkIntLiteralRanges(const std::vector<Expr *> &exprs);
    std::unordered_set<const Expr *> outOfRangeLiterals_;
    // Operand of the '&' currently being checked (a one-past-the-end index is valid there).
    const Expr *addressOfOperand_ = nullptr;

    std::vector<FnContext> fnStack_;
    FnContext *curFn() { return fnStack_.empty() ? nullptr : &fnStack_.back(); }
    uint32_t monoDepth_ = 0;

    // Active substitution map when checking cloned generic AST bodies
    std::unordered_map<std::string, TypePtr> activeTypeSubs_;
    std::unordered_map<std::string, ConstGenericVal> activeConstSubs_;
};

} // namespace krust
