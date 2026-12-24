#include "krust/CodeGen/TargetABI.h"

#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/Intrinsics.h>

#include <algorithm>

namespace krust {

TargetABI::TargetABI(const TargetInfo &target, LayoutCalculator &layout)
    : target_(target), layout_(layout) {}

llvm::Type *TargetABI::getLLVMVaListType(llvm::LLVMContext &ctx) const {
    auto *ptrTy = llvm::PointerType::get(ctx, 0);
    auto *i32Ty = llvm::Type::getInt32Ty(ctx);
    switch (target_.vaListKind()) {
        case VaListKind::SysVX86_64:
            // struct __va_list_tag { u32 gp_offset; u32 fp_offset; void *overflow_arg_area; void *reg_save_area; }
            return llvm::StructType::get(ctx, {i32Ty, i32Ty, ptrTy, ptrTy}, /*isPacked=*/false);
        case VaListKind::AAPCS64:
            // struct __va_list { void *__stack; void *__gr_top; void *__vr_top; i32 __gr_offs; i32 __vr_offs; }
            return llvm::StructType::get(ctx, {ptrTy, ptrTy, ptrTy, i32Ty, i32Ty}, /*isPacked=*/false);
        case VaListKind::Win64:
        case VaListKind::GenericPtr:
            return ptrTy;
    }
    return ptrTy;
}

TargetABI::SysVClass TargetABI::mergeClass(SysVClass a, SysVClass b) {
    if (a == b) return a;
    if (a == SysVClass::NoClass) return b;
    if (b == SysVClass::NoClass) return a;
    if (a == SysVClass::Memory || b == SysVClass::Memory) return SysVClass::Memory;
    if (a == SysVClass::Integer || b == SysVClass::Integer) return SysVClass::Integer;
    return SysVClass::SSE;
}

void TargetABI::classifySysVRecursive(TypePtr ty, uint64_t baseOffset,
                                      SysVClass &lo, SysVClass &hi) const {
    if (!ty) return;
    auto update = [&](uint64_t off, SysVClass cls) {
        if (off < 8) lo = mergeClass(lo, cls);
        else hi = mergeClass(hi, cls);
    };

    switch (ty->kind) {
        case TypeKind::Bool:
        case TypeKind::Int:
        case TypeKind::Ptr:
        case TypeKind::FnPtr:
        case TypeKind::Enum: {
            uint64_t sz = layout_.sizeOf(ty);
            if (sz > 8 && ty->isInt() && ty->bitWidth == 128) {
                update(baseOffset, SysVClass::Integer);
                update(baseOffset + 8, SysVClass::Integer);
            } else {
                update(baseOffset, SysVClass::Integer);
            }
            break;
        }
        case TypeKind::Float:
            update(baseOffset, SysVClass::SSE);
            break;
        case TypeKind::Array: {
            uint64_t esz = layout_.sizeOf(ty->elemType);
            for (uint64_t i = 0; i < ty->arrayLen; ++i) {
                classifySysVRecursive(ty->elemType, baseOffset + i * esz, lo, hi);
            }
            break;
        }
        case TypeKind::Struct:
        case TypeKind::Union: {
            auto lay = layout_.computeRecordLayout(ty);
            if (!lay) {
                lo = hi = SysVClass::Memory;
                return;
            }
            const auto &fields = ty->isStruct() ? ty->structDecl->fields : ty->unionDecl->fields;
            const auto &gparams =
                ty->isStruct() ? ty->structDecl->genericParams : ty->unionDecl->genericParams;
            for (size_t i = 0; i < fields.size(); ++i) {
                if (i >= lay->fieldOffsets.size()) break;
                TypePtr fty = fields[i].resolvedType;
                if (!gparams.empty() && !ty->genericArgs.empty()) {
                    fty = layout_.substituteFieldType(fty, gparams, ty->genericArgs);
                }
                classifySysVRecursive(fty, baseOffset + lay->fieldOffsets[i], lo, hi);
            }
            break;
        }
        default:
            lo = hi = SysVClass::Memory;
            break;
    }
}

llvm::Type *TargetABI::eightbyteLLVMType(SysVClass cls, uint64_t byteSize,
                                         llvm::LLVMContext &ctx) const {
    if (cls == SysVClass::SSE) {
        if (byteSize <= 4) return llvm::Type::getFloatTy(ctx);
        return llvm::Type::getDoubleTy(ctx);
    }
    if (byteSize <= 1) return llvm::Type::getInt8Ty(ctx);
    if (byteSize <= 2) return llvm::Type::getInt16Ty(ctx);
    if (byteSize <= 4) return llvm::Type::getInt32Ty(ctx);
    return llvm::Type::getInt64Ty(ctx);
}

ABIArgInfo TargetABI::classifyParam(TypePtr ty, llvm::Type *llvmTy, llvm::LLVMContext &ctx,
                                    bool isCAbi) const {
    ABIArgInfo info;
    info.origType = llvmTy;
    if (!ty || ty->isUnit() || ty->isVoid()) {
        info.kind = ABIArgInfo::Kind::Ignore;
        return info;
    }
    if (!isCAbi || !ty->isAggregate()) {
        info.kind = ABIArgInfo::Kind::Direct;
        return info;
    }

    uint64_t size = layout_.sizeOf(ty);
    uint64_t align = layout_.alignOf(ty);
    info.align = align;

    if (target_.isSysVX86_64()) {
        if (size == 0) {
            info.kind = ABIArgInfo::Kind::Ignore;
            return info;
        }
        if (size > 16) {
            info.kind = ABIArgInfo::Kind::IndirectByVal;
            return info;
        }
        SysVClass lo = SysVClass::NoClass, hi = SysVClass::NoClass;
        classifySysVRecursive(ty, 0, lo, hi);
        if (lo == SysVClass::Memory || hi == SysVClass::Memory) {
            info.kind = ABIArgInfo::Kind::IndirectByVal;
            return info;
        }
        if (size <= 8) {
            info.kind = ABIArgInfo::Kind::Coerce;
            info.coerceType = eightbyteLLVMType(lo, size, ctx);
            return info;
        }
        auto *loTy = eightbyteLLVMType(lo, 8, ctx);
        auto *hiTy = eightbyteLLVMType(hi, size - 8, ctx);
        info.kind = ABIArgInfo::Kind::Coerce;
        info.coerceType = llvm::StructType::get(ctx, {loTy, hiTy});
        return info;
    }

    // Win64 passes aggregates not of size 1/2/4/8 indirectly
    if (target_.isWin64() && !(size == 1 || size == 2 || size == 4 || size == 8)) {
        info.kind = ABIArgInfo::Kind::IndirectByVal;
        return info;
    }

    info.kind = ABIArgInfo::Kind::Direct;
    return info;
}

ABIArgInfo TargetABI::classifyReturn(TypePtr ty, llvm::Type *llvmTy, llvm::LLVMContext &ctx,
                                     bool isCAbi) const {
    ABIArgInfo info;
    info.origType = llvmTy;
    if (!ty || ty->isUnit() || ty->isVoid()) {
        info.kind = ABIArgInfo::Kind::Ignore;
        return info;
    }
    if (!isCAbi || !ty->isAggregate()) {
        info.kind = ABIArgInfo::Kind::Direct;
        return info;
    }

    uint64_t size = layout_.sizeOf(ty);
    uint64_t align = layout_.alignOf(ty);
    info.align = align;

    if (target_.isSysVX86_64()) {
        if (size == 0) {
            info.kind = ABIArgInfo::Kind::Ignore;
            return info;
        }
        if (size > 16) {
            info.kind = ABIArgInfo::Kind::IndirectSRet;
            return info;
        }
        SysVClass lo = SysVClass::NoClass, hi = SysVClass::NoClass;
        classifySysVRecursive(ty, 0, lo, hi);
        if (lo == SysVClass::Memory || hi == SysVClass::Memory) {
            info.kind = ABIArgInfo::Kind::IndirectSRet;
            return info;
        }
        if (size <= 8) {
            info.kind = ABIArgInfo::Kind::Coerce;
            info.coerceType = eightbyteLLVMType(lo, size, ctx);
            return info;
        }
        auto *loTy = eightbyteLLVMType(lo, 8, ctx);
        auto *hiTy = eightbyteLLVMType(hi, size - 8, ctx);
        info.kind = ABIArgInfo::Kind::Coerce;
        info.coerceType = llvm::StructType::get(ctx, {loTy, hiTy});
        return info;
    }

    info.kind = ABIArgInfo::Kind::Direct;
    return info;
}

void TargetABI::emitVaStart(llvm::IRBuilder<> &builder, llvm::Module &mod,
                            llvm::Value *apPtr) const {
    auto *ptrTy = builder.getPtrTy(0);
    auto *fn = llvm::Intrinsic::getOrInsertDeclaration(&mod, llvm::Intrinsic::vastart, {ptrTy});
    builder.CreateCall(fn, {apPtr});
}

void TargetABI::emitVaCopy(llvm::IRBuilder<> &builder, llvm::Module &mod,
                           llvm::Value *dstPtr, llvm::Value *srcPtr) const {
    auto *ptrTy = builder.getPtrTy(0);
    auto *fn = llvm::Intrinsic::getOrInsertDeclaration(&mod, llvm::Intrinsic::vacopy, {ptrTy});
    builder.CreateCall(fn, {dstPtr, srcPtr});
}

void TargetABI::emitVaEnd(llvm::IRBuilder<> &builder, llvm::Module &mod,
                          llvm::Value *apPtr) const {
    auto *ptrTy = builder.getPtrTy(0);
    auto *fn = llvm::Intrinsic::getOrInsertDeclaration(&mod, llvm::Intrinsic::vaend, {ptrTy});
    builder.CreateCall(fn, {apPtr});
}

llvm::Value *TargetABI::emitVaArg(llvm::IRBuilder<> &builder, llvm::Module &mod,
                                  llvm::Value *apPtr, TypePtr targetTy,
                                  llvm::Type *llvmTargetTy) const {
    (void)mod;
    auto &ctx = builder.getContext();
    if (!target_.isSysVX86_64()) {
        return builder.CreateVAArg(apPtr, llvmTargetTy, "vaarg");
    }

    // Exact x86_64 System V ABI va_arg lowering matching Clang
    auto *fn = builder.GetInsertBlock()->getParent();
    auto *vaTagTy = getLLVMVaListType(ctx);
    auto *i32Ty = builder.getInt32Ty();
    auto *i64Ty = builder.getInt64Ty();
    auto *i8Ty = builder.getInt8Ty();
    auto *ptrTy = builder.getPtrTy(0);

    uint64_t size = layout_.sizeOf(targetTy);
    uint64_t align = std::max<uint64_t>(8, layout_.alignOf(targetTy));

    SysVClass lo = SysVClass::NoClass, hi = SysVClass::NoClass;
    classifySysVRecursive(targetTy, 0, lo, hi);

    bool isSSE = (size <= 8 && lo == SysVClass::SSE);
    bool isSingleGP = (size <= 8 && !isSSE && lo != SysVClass::Memory);
    bool isTwoGP = (size > 8 && size <= 16 && lo == SysVClass::Integer && hi == SysVClass::Integer);
    bool isMixedTwoReg = (size > 8 && size <= 16 &&
                          ((lo == SysVClass::Integer && hi == SysVClass::SSE) ||
                           (lo == SysVClass::SSE && hi == SysVClass::Integer)));

    auto *inRegBB = llvm::BasicBlock::Create(ctx, "vaarg.in_reg", fn);
    auto *inMemBB = llvm::BasicBlock::Create(ctx, "vaarg.in_mem", fn);
    auto *endBB = llvm::BasicBlock::Create(ctx, "vaarg.end", fn);

    llvm::Value *regAddrVal = nullptr;
    if (isSingleGP || isSSE || isTwoGP) {
        unsigned fieldIdx = isSSE ? 1 : 0;
        uint32_t limit = isSSE ? 160u : (isTwoGP ? 32u : 40u);
        uint32_t step = isSSE ? 16u : (isTwoGP ? 16u : 8u);

        auto *offPtr = builder.CreateStructGEP(vaTagTy, apPtr, fieldIdx, "offset_p");
        auto *curOff = builder.CreateLoad(i32Ty, offPtr, "offset");
        auto *fitsInReg = builder.CreateICmpULE(curOff, llvm::ConstantInt::get(i32Ty, limit), "fits_in_reg");
        builder.CreateCondBr(fitsInReg, inRegBB, inMemBB);

        // Register save area path
        builder.SetInsertPoint(inRegBB);
        auto *regSaveAreaPtr = builder.CreateStructGEP(vaTagTy, apPtr, 3, "reg_save_area_p");
        auto *regSaveArea = builder.CreateLoad(ptrTy, regSaveAreaPtr, "reg_save_area");
        regAddrVal = builder.CreateGEP(i8Ty, regSaveArea, curOff, "reg_addr");
        auto *nextOff = builder.CreateAdd(curOff, llvm::ConstantInt::get(i32Ty, step), "next_off");
        builder.CreateStore(nextOff, offPtr);
        builder.CreateBr(endBB);
    } else if (isMixedTwoReg) {
        auto *gpOffPtr = builder.CreateStructGEP(vaTagTy, apPtr, 0, "gp_offset_p");
        auto *fpOffPtr = builder.CreateStructGEP(vaTagTy, apPtr, 1, "fp_offset_p");
        auto *gpOff = builder.CreateLoad(i32Ty, gpOffPtr, "gp_offset");
        auto *fpOff = builder.CreateLoad(i32Ty, fpOffPtr, "fp_offset");
        auto *gpFits = builder.CreateICmpULE(gpOff, llvm::ConstantInt::get(i32Ty, 40u), "gp_fits");
        auto *fpFits = builder.CreateICmpULE(fpOff, llvm::ConstantInt::get(i32Ty, 160u), "fp_fits");
        auto *bothFit = builder.CreateAnd(gpFits, fpFits, "both_fit");
        builder.CreateCondBr(bothFit, inRegBB, inMemBB);

        builder.SetInsertPoint(inRegBB);
        auto *regSaveAreaPtr = builder.CreateStructGEP(vaTagTy, apPtr, 3, "reg_save_area_p");
        auto *regSaveArea = builder.CreateLoad(ptrTy, regSaveAreaPtr, "reg_save_area");
        llvm::Value *gpAddr = builder.CreateGEP(i8Ty, regSaveArea, gpOff, "gp_reg_addr");
        llvm::Value *fpAddr = builder.CreateGEP(i8Ty, regSaveArea, fpOff, "fp_reg_addr");
        llvm::Value *gpVal = builder.CreateAlignedLoad(i64Ty, gpAddr, llvm::Align(8), "gp_part");
        llvm::Value *fpVal = builder.CreateAlignedLoad(i64Ty, fpAddr, llvm::Align(8), "fp_part");
        llvm::IRBuilder<> entryTmp(&fn->getEntryBlock(), fn->getEntryBlock().begin());
        auto *tmpSlot = entryTmp.CreateAlloca(llvm::ArrayType::get(i64Ty, 2), nullptr, "vaarg.mixed");
        tmpSlot->setAlignment(llvm::Align(8));
        auto *slotLo = builder.CreateGEP(i64Ty, tmpSlot, builder.getInt64(0), "mixed.lo");
        auto *slotHi = builder.CreateGEP(i64Ty, tmpSlot, builder.getInt64(1), "mixed.hi");
        builder.CreateAlignedStore(lo == SysVClass::Integer ? gpVal : fpVal, slotLo, llvm::Align(8));
        builder.CreateAlignedStore(hi == SysVClass::Integer ? gpVal : fpVal, slotHi, llvm::Align(8));
        builder.CreateStore(builder.CreateAdd(gpOff, llvm::ConstantInt::get(i32Ty, 8u)), gpOffPtr);
        builder.CreateStore(builder.CreateAdd(fpOff, llvm::ConstantInt::get(i32Ty, 16u)), fpOffPtr);
        regAddrVal = tmpSlot;
        builder.CreateBr(endBB);
    } else {
        // Memory class (> 16B or SSE+SSE) — jump straight to overflow_arg_area
        builder.CreateBr(inMemBB);
        inRegBB->eraseFromParent();
    }

    // Overflow stack argument area path
    builder.SetInsertPoint(inMemBB);
    auto *ovfPtr = builder.CreateStructGEP(vaTagTy, apPtr, 2, "overflow_arg_area_p");
    auto *ovfArea = builder.CreateLoad(ptrTy, ovfPtr, "overflow_arg_area");
    llvm::Value *alignedAddr = ovfArea;
    if (align > 8) {
        auto *addrInt = builder.CreatePtrToInt(ovfArea, i64Ty);
        auto *add = builder.CreateAdd(addrInt, llvm::ConstantInt::get(i64Ty, align - 1));
        auto *masked = builder.CreateAnd(add, llvm::ConstantInt::get(i64Ty, ~(align - 1)));
        alignedAddr = builder.CreateIntToPtr(masked, ptrTy);
    }
    uint64_t advance = LayoutCalculator::alignUp(size, 8);
    auto *nextOvf = builder.CreateGEP(i8Ty, alignedAddr, llvm::ConstantInt::get(i64Ty, advance), "next_ovf");
    builder.CreateStore(nextOvf, ovfPtr);
    builder.CreateBr(endBB);

    builder.SetInsertPoint(endBB);
    llvm::Value *addr = alignedAddr;
    if (regAddrVal) {
        auto *phi = builder.CreatePHI(ptrTy, 2, "vaarg.addr");
        phi->addIncoming(regAddrVal, inRegBB);
        phi->addIncoming(alignedAddr, inMemBB);
        addr = phi;
    }

    uint64_t loadAlign = std::min<uint64_t>(8, std::max<uint64_t>(1, layout_.alignOf(targetTy)));
    return builder.CreateAlignedLoad(llvmTargetTy, addr, llvm::Align(loadAlign), "vaarg.val");
}

} // namespace krust
