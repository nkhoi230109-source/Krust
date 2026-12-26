#pragma once

#include "krust/AST/AST.h"
#include "krust/AST/Type.h"
#include "krust/Basic/Diagnostic.h"
#include "krust/CodeGen/TargetABI.h"
#include "krust/Sema/Layout.h"

#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Value.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace krust {

class CGModule {
public:
    CGModule(llvm::LLVMContext &llvmCtx, llvm::Module &mod,
             const TargetInfo &target, LayoutCalculator &layout,
             DiagnosticsEngine &diags);

    bool emitTranslationUnit(const TranslationUnit &tu);

private:
    struct LocalSlot {
        llvm::AllocaInst *alloca = nullptr;
        TypePtr type = nullptr;
    };

    struct LoopTarget {
        llvm::BasicBlock *breakBB = nullptr;
        llvm::BasicBlock *continueBB = nullptr;
        llvm::AllocaInst *breakValSlot = nullptr;
        TypePtr breakType = nullptr;
    };

    // Type lowering
    llvm::Type *toLLVMType(TypePtr ty);
    llvm::StructType *getOrCreateAggregateType(TypePtr aggTy);
    llvm::FunctionType *createLLVMFunctionType(TypePtr retTy, const std::vector<TypePtr> &paramTys,
                                               bool isVariadic, bool isCAbi,
                                               std::vector<ABIArgInfo> &outParamInfos,
                                               ABIArgInfo &outRetInfo, SysVRegState *outRegs = nullptr);

    // Globals & Function declarations
    void emitAggregateTypes(const TranslationUnit &tu);
    void declareStatic(const StaticDecl *sd);
    void emitStaticDef(const StaticDecl *sd);
    void declareFn(const FnDecl *fn);
    void declareMethod(const MethodDecl *m);
    void emitFnBody(const FnDecl *fn);
    void emitMethodBody(const MethodDecl *m);
    void emitBodyCommon(llvm::Function *llvmFn, TypePtr retTy, bool isCAbi,
                        const std::vector<ParamDecl> &params, const ParamDecl *selfParam,
                        const Expr *body);

    // Entry-block alloca helper
    llvm::AllocaInst *createEntryAlloca(llvm::Function *fn, llvm::Type *ty,
                                        uint64_t align, const std::string &name);

    // Statements & Expressions
    void emitStmt(const Stmt *s);
    llvm::Value *emitBlock(const Expr *blk);
    llvm::Value *emitExpr(const Expr *e);
    llvm::Value *emitLValue(const Expr *e);
    llvm::Value *emitPath(const Expr *e);
    llvm::Value *emitUnary(const Expr *e);
    llvm::Value *emitBinary(const Expr *e);
    llvm::Value *emitAssign(const Expr *e);
    llvm::Value *emitCast(const Expr *e);
    llvm::Value *emitCastValue(llvm::Value *val, TypePtr fromTy, TypePtr toTy);
    llvm::Value *emitCall(const Expr *e);
    llvm::Value *emitCallCommon(llvm::Value *calleePtr, const std::vector<Expr *> &args,
                                llvm::Value *extraSelfVal, TypePtr extraSelfTy,
                                TypePtr fnPtrTy, bool isVariadicCall, uint32_t fixedCount);
    llvm::Value *emitMember(const Expr *e);
    llvm::Value *emitMethodCall(const Expr *e);
    llvm::Value *emitIndex(const Expr *e);
    llvm::Value *emitStructInit(const Expr *e);
    llvm::Value *emitArrayInit(const Expr *e);
    llvm::Value *emitArrayRepeat(const Expr *e);
    llvm::Value *emitIf(const Expr *e);
    llvm::Value *emitWhile(const Expr *e);
    llvm::Value *emitLoop(const Expr *e);
    llvm::Value *emitMatch(const Expr *e);
    llvm::Value *emitPatternCond(llvm::Value *scrutVal, TypePtr scrutTy, const Pattern *pat);
    llvm::Value *emitCString(const std::string &bytes);

    llvm::Value *coerceAggregateForCArg(llvm::Value *val, TypePtr ty, const ABIArgInfo &info);
    llvm::Value *uncoerceAggregateFromCArg(llvm::Value *raw, TypePtr ty, const ABIArgInfo &info);
    llvm::Value *promoteVarArg(llvm::Value *val, TypePtr ty);
    llvm::Value *loadTyped(llvm::Value *ptr, TypePtr ty, const std::string &name = "",
                           uint64_t overrideAlign = 0);
    void storeTyped(llvm::Value *val, llvm::Value *ptr, TypePtr ty, uint64_t overrideAlign = 0);
    llvm::Value *fieldGEP(llvm::Value *basePtr, TypePtr aggTy, uint32_t fieldIdx);
    llvm::Value *fieldGEPPath(llvm::Value *basePtr, TypePtr aggTy, uint32_t fieldIdx,
                              const std::vector<uint32_t> &path);

    bool blockTerminated() const {
        return builder_.GetInsertBlock() && builder_.GetInsertBlock()->hasTerminator();
    }

    llvm::LLVMContext &ctx_;
    llvm::Module &mod_;
    llvm::IRBuilder<> builder_;
    const TargetInfo &target_;
    LayoutCalculator &layout_;
    DiagnosticsEngine &diags_;
    TargetABI abi_;

    llvm::Constant *emitStaticScalar(const Expr *e, TypePtr ty);
    llvm::Constant *emitStaticInit(const Expr *e, TypePtr ty);
    void requireAggregateAbiSupport(TypePtr ty);
    bool reportedUnsupportedAbi_ = false;

    std::unordered_map<TypePtr, llvm::StructType *> aggTypes_;
    // Map (aggType, fieldIdx) -> LLVM struct element index (accounts for inserted padding fields!)
    std::unordered_map<TypePtr, std::vector<uint32_t>> aggFieldMap_;
    std::unordered_map<std::string, llvm::GlobalVariable *> globals_;
    std::unordered_map<std::string, llvm::Function *> functions_;
    std::unordered_map<std::string, llvm::GlobalVariable *> cstrings_;

    // Current function state
    llvm::Function *curFn_ = nullptr;
    TypePtr curRetTy_ = nullptr;
    bool curIsCAbi_ = false;
    ABIArgInfo curRetInfo_;
    llvm::Value *curSRetPtr_ = nullptr;
    std::unordered_map<const void *, LocalSlot> locals_;
    std::vector<LoopTarget> loopStack_;
    std::unordered_map<const Stmt *, llvm::AllocaInst *> letSlots_;
    llvm::Value *selfParamVal_ = nullptr;
    const ParamDecl *curSelfParam_ = nullptr;
};

} // namespace krust
