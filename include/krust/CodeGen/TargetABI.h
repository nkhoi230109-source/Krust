#pragma once

#include "krust/AST/Type.h"
#include "krust/Basic/TargetInfo.h"
#include "krust/Sema/Layout.h"

#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Type.h>
#include <llvm/IR/Value.h>

namespace krust {

struct ABIArgInfo {
    enum class Kind {
        Direct,       // pass directly as original LLVM type
        Coerce,       // pass coerced to coerceType (e.g. SysV eightbytes { i64, double })
        IndirectByVal,// pass pointer with byval(T)
        IndirectSRet, // return value via hidden first sret(T) pointer argument
        Ignore,       // unit / zero-sized
    };

    enum class ExtKind {
        None,
        ZExt,
        SExt,
    };

    Kind kind = Kind::Direct;
    ExtKind ext = ExtKind::None;
    llvm::Type *coerceType = nullptr;
    llvm::Type *origType = nullptr;
    uint64_t align = 1;

    bool isIndirect() const { return kind == Kind::IndirectByVal || kind == Kind::IndirectSRet; }
};

struct SysVRegState {
    uint32_t freeIntRegs = 6;
    uint32_t freeSSERegs = 8;
};

class TargetABI {
public:
    TargetABI(const TargetInfo &target, LayoutCalculator &layout);

    const TargetInfo &target() const { return target_; }

    llvm::Type *getLLVMVaListType(llvm::LLVMContext &ctx) const;

    // Classify C ABI parameter and return types
    ABIArgInfo classifyParam(TypePtr ty, llvm::Type *llvmTy, llvm::LLVMContext &ctx,
                             bool isCAbi, SysVRegState *regs = nullptr) const;
    ABIArgInfo classifyReturn(TypePtr ty, llvm::Type *llvmTy, llvm::LLVMContext &ctx,
                              bool isCAbi) const;

    // Emit va_list intrinsics & target-ABI va_arg lowering
    void emitVaStart(llvm::IRBuilder<> &builder, llvm::Module &mod, llvm::Value *apPtr) const;
    void emitVaCopy(llvm::IRBuilder<> &builder, llvm::Module &mod,
                    llvm::Value *dstPtr, llvm::Value *srcPtr) const;
    void emitVaEnd(llvm::IRBuilder<> &builder, llvm::Module &mod, llvm::Value *apPtr) const;
    llvm::Value *emitVaArg(llvm::IRBuilder<> &builder, llvm::Module &mod,
                           llvm::Value *apPtr, TypePtr targetTy, llvm::Type *llvmTargetTy) const;

private:
    enum class SysVClass {
        NoClass,
        Integer,
        SSE,
        Memory,
    };

    static SysVClass mergeClass(SysVClass a, SysVClass b);
    static ABIArgInfo::ExtKind narrowExtKind(TypePtr ty);
    bool hasUnalignedField(TypePtr ty, uint64_t baseOffset = 0) const;
    void classifySysVRecursive(TypePtr ty, uint64_t baseOffset,
                               SysVClass &lo, SysVClass &hi) const;
    llvm::Type *eightbyteLLVMType(SysVClass cls, uint64_t byteSize, llvm::LLVMContext &ctx) const;
    llvm::Type *win64CoerceIntType(uint64_t byteSize, llvm::LLVMContext &ctx) const;

    const TargetInfo &target_;
    LayoutCalculator &layout_;
};

} // namespace krust
