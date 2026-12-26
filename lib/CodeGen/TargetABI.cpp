#include "krust/CodeGen/TargetABI.h"

#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/Intrinsics.h>

#include <algorithm>

namespace krust
{

TargetABI::TargetABI(const TargetInfo &target, LayoutCalculator &layout) : target_(target), layout_(layout)
{}

llvm::Type *TargetABI::getLLVMVaListType(llvm::LLVMContext &ctx) const
{
    auto *ptrTy = llvm::PointerType::get(ctx, 0);
    auto *i32Ty = llvm::Type::getInt32Ty(ctx);
    switch (target_.vaListKind())
    {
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

TargetABI::SysVClass TargetABI::mergeClass(SysVClass a, SysVClass b)
{
    if (a == b)
        return a;
    if (a == SysVClass::NoClass)
        return b;
    if (b == SysVClass::NoClass)
        return a;
    if (a == SysVClass::Memory || b == SysVClass::Memory)
        return SysVClass::Memory;
    if (a == SysVClass::Integer || b == SysVClass::Integer)
        return SysVClass::Integer;
    return SysVClass::SSE;
}

ABIArgInfo::ExtKind TargetABI::narrowExtKind(TypePtr ty)
{
    if (!ty)
        return ABIArgInfo::ExtKind::None;
    if (ty->isBool())
        return ABIArgInfo::ExtKind::ZExt;
    if (ty->isInt() && !ty->isPtrSized && ty->bitWidth < 32)
    {
        return ty->isSigned ? ABIArgInfo::ExtKind::SExt : ABIArgInfo::ExtKind::ZExt;
    }
    if (ty->isEnum() && ty->enumDecl && ty->enumDecl->resolvedUnderlyingType)
    {
        TypePtr u = ty->enumDecl->resolvedUnderlyingType;
        if (u->isInt() && !u->isPtrSized && u->bitWidth < 32)
        {
            return u->isSigned ? ABIArgInfo::ExtKind::SExt : ABIArgInfo::ExtKind::ZExt;
        }
    }
    return ABIArgInfo::ExtKind::None;
}

bool TargetABI::hasUnalignedField(TypePtr ty, uint64_t baseOffset) const
{
    if (!ty)
        return false;
    switch (ty->kind)
    {
    case TypeKind::Bool:
    case TypeKind::Int:
    case TypeKind::Float:
    case TypeKind::Ptr:
    case TypeKind::FnPtr:
    case TypeKind::Enum:
    case TypeKind::VaList: {
        uint64_t natAlign = layout_.alignOf(ty);
        return natAlign > 1 && (baseOffset % natAlign) != 0;
    }
    case TypeKind::Array: {
        uint64_t esz = layout_.sizeOf(ty->elemType);
        for (uint64_t i = 0; i < ty->arrayLen; ++i)
        {
            if (hasUnalignedField(ty->elemType, baseOffset + i * esz))
                return true;
        }
        return false;
    }
    case TypeKind::Struct:
    case TypeKind::Union: {
        auto lay = layout_.computeRecordLayout(ty);
        if (!lay)
            return false;
        const auto &fields = ty->isStruct() ? ty->structDecl->fields : ty->unionDecl->fields;
        const auto &gparams = ty->isStruct() ? ty->structDecl->genericParams : ty->unionDecl->genericParams;
        for (size_t i = 0; i < fields.size(); ++i)
        {
            if (i >= lay->fieldOffsets.size())
                break;
            TypePtr fty = fields[i].resolvedType;
            if (!gparams.empty() && !ty->genericArgs.empty())
            {
                fty = layout_.substituteFieldType(fty, gparams, ty->genericArgs);
            }
            if (hasUnalignedField(fty, baseOffset + lay->fieldOffsets[i]))
                return true;
        }
        return false;
    }
    default:
        return false;
    }
}

void TargetABI::classifySysVRecursive(TypePtr ty, uint64_t baseOffset, SysVClass &lo, SysVClass &hi) const
{
    if (!ty)
        return;
    auto updateRange = [&](uint64_t off, uint64_t sz, SysVClass cls) {
        if (sz == 0)
            return;
        uint64_t end = off + sz - 1;
        if (end >= 16)
        {
            lo = hi = SysVClass::Memory;
            return;
        }
        if (off < 8)
            lo = mergeClass(lo, cls);
        if (end >= 8)
            hi = mergeClass(hi, cls);
    };

    switch (ty->kind)
    {
    case TypeKind::Bool:
    case TypeKind::Int:
    case TypeKind::Ptr:
    case TypeKind::FnPtr:
    case TypeKind::Enum: {
        uint64_t sz = layout_.sizeOf(ty);
        if (sz > 8 && ty->isInt() && ty->bitWidth == 128)
        {
            updateRange(baseOffset, 8, SysVClass::Integer);
            updateRange(baseOffset + 8, 8, SysVClass::Integer);
        }
        else
        {
            updateRange(baseOffset, sz, SysVClass::Integer);
        }
        break;
    }
    case TypeKind::Float:
        updateRange(baseOffset, layout_.sizeOf(ty), SysVClass::SSE);
        break;
    case TypeKind::Array: {
        uint64_t esz = layout_.sizeOf(ty->elemType);
        for (uint64_t i = 0; i < ty->arrayLen; ++i)
        {
            classifySysVRecursive(ty->elemType, baseOffset + i * esz, lo, hi);
            if (lo == SysVClass::Memory || hi == SysVClass::Memory)
                return;
        }
        break;
    }
    case TypeKind::Struct:
    case TypeKind::Union: {
        // System V AMD64 ABI §3.2.3: any unaligned field forces the whole aggregate to MEMORY.
        if (baseOffset == 0 && hasUnalignedField(ty, 0))
        {
            lo = hi = SysVClass::Memory;
            return;
        }
        auto lay = layout_.computeRecordLayout(ty);
        if (!lay)
        {
            lo = hi = SysVClass::Memory;
            return;
        }
        const auto &fields = ty->isStruct() ? ty->structDecl->fields : ty->unionDecl->fields;
        const auto &gparams = ty->isStruct() ? ty->structDecl->genericParams : ty->unionDecl->genericParams;
        for (size_t i = 0; i < fields.size(); ++i)
        {
            if (i >= lay->fieldOffsets.size())
                break;
            TypePtr fty = fields[i].resolvedType;
            if (!gparams.empty() && !ty->genericArgs.empty())
            {
                fty = layout_.substituteFieldType(fty, gparams, ty->genericArgs);
            }
            classifySysVRecursive(fty, baseOffset + lay->fieldOffsets[i], lo, hi);
            if (lo == SysVClass::Memory || hi == SysVClass::Memory)
                return;
        }
        break;
    }
    default:
        lo = hi = SysVClass::Memory;
        break;
    }
}

llvm::Type *TargetABI::eightbyteLLVMType(SysVClass cls, uint64_t byteSize, llvm::LLVMContext &ctx) const
{
    if (cls == SysVClass::SSE)
    {
        if (byteSize <= 4)
            return llvm::Type::getFloatTy(ctx);
        return llvm::Type::getDoubleTy(ctx);
    }
    if (byteSize <= 1)
        return llvm::Type::getInt8Ty(ctx);
    if (byteSize <= 2)
        return llvm::Type::getInt16Ty(ctx);
    if (byteSize <= 4)
        return llvm::Type::getInt32Ty(ctx);
    return llvm::Type::getInt64Ty(ctx);
}

llvm::Type *TargetABI::win64CoerceIntType(uint64_t byteSize, llvm::LLVMContext &ctx) const
{
    if (byteSize == 1)
        return llvm::Type::getInt8Ty(ctx);
    if (byteSize == 2)
        return llvm::Type::getInt16Ty(ctx);
    if (byteSize == 4)
        return llvm::Type::getInt32Ty(ctx);
    if (byteSize == 8)
        return llvm::Type::getInt64Ty(ctx);
    return nullptr;
}

ABIArgInfo TargetABI::classifyParam(TypePtr ty, llvm::Type *llvmTy, llvm::LLVMContext &ctx, bool isCAbi,
                                    SysVRegState *regs) const
{
    ABIArgInfo info;
    info.origType = llvmTy;
    if (!ty || ty->isUnit() || ty->isVoid())
    {
        info.kind = ABIArgInfo::Kind::Ignore;
        return info;
    }
    if (!isCAbi)
    {
        info.kind = ABIArgInfo::Kind::Direct;
        return info;
    }
    if (!ty->isAggregate())
    {
        info.kind = ABIArgInfo::Kind::Direct;
        info.ext = narrowExtKind(ty);
        if (regs && target_.isSysVX86_64())
        {
            if (ty->isFloat())
            {
                if (regs->freeSSERegs >= 1)
                    regs->freeSSERegs -= 1;
            }
            else
            {
                uint32_t needInt = (ty->isInt() && ty->bitWidth == 128) ? 2u : 1u;
                if (regs->freeIntRegs >= needInt)
                    regs->freeIntRegs -= needInt;
            }
        }
        return info;
    }

    uint64_t size = layout_.sizeOf(ty);
    uint64_t align = layout_.alignOf(ty);
    info.align = align;

    if (target_.isSysVX86_64())
    {
        if (size == 0)
        {
            info.kind = ABIArgInfo::Kind::Ignore;
            return info;
        }
        if (size > 16)
        {
            info.kind = ABIArgInfo::Kind::IndirectByVal;
            return info;
        }
        SysVClass lo = SysVClass::NoClass, hi = SysVClass::NoClass;
        classifySysVRecursive(ty, 0, lo, hi);
        if (lo == SysVClass::Memory || hi == SysVClass::Memory)
        {
            info.kind = ABIArgInfo::Kind::IndirectByVal;
            return info;
        }
        if (lo == SysVClass::NoClass && hi == SysVClass::NoClass)
        {
            info.kind = ABIArgInfo::Kind::Ignore;
            return info;
        }
        if (lo == SysVClass::NoClass)
        {
            info.kind = ABIArgInfo::Kind::IndirectByVal;
            return info;
        }

        uint32_t needInt = (lo == SysVClass::Integer ? 1u : 0u) + (hi == SysVClass::Integer ? 1u : 0u);
        uint32_t needSSE = (lo == SysVClass::SSE ? 1u : 0u) + (hi == SysVClass::SSE ? 1u : 0u);
        if (regs && (needInt > regs->freeIntRegs || needSSE > regs->freeSSERegs))
        {
            // SysV ABI §3.2.3: eightbytes are assigned atomically; if all do not fit, pass entire arg on stack.
            info.kind = ABIArgInfo::Kind::IndirectByVal;
            return info;
        }
        if (regs)
        {
            regs->freeIntRegs -= needInt;
            regs->freeSSERegs -= needSSE;
        }

        if (hi == SysVClass::NoClass)
        {
            info.kind = ABIArgInfo::Kind::Coerce;
            info.coerceType = eightbyteLLVMType(lo, std::min<uint64_t>(size, 8), ctx);
            return info;
        }
        auto *loTy = eightbyteLLVMType(lo, 8, ctx);
        auto *hiTy = eightbyteLLVMType(hi, size - 8, ctx);
        info.kind = ABIArgInfo::Kind::Coerce;
        info.coerceType = llvm::StructType::get(ctx, {loTy, hiTy});
        return info;
    }

    if (target_.isWin64())
    {
        if (size == 0)
        {
            info.kind = ABIArgInfo::Kind::Ignore;
            return info;
        }
        if (llvm::Type *intTy = win64CoerceIntType(size, ctx))
        {
            info.kind = ABIArgInfo::Kind::Coerce;
            info.coerceType = intTy;
            return info;
        }
        info.kind = ABIArgInfo::Kind::IndirectByVal;
        return info;
    }

    info.kind = ABIArgInfo::Kind::Direct;
    return info;
}

ABIArgInfo TargetABI::classifyReturn(TypePtr ty, llvm::Type *llvmTy, llvm::LLVMContext &ctx, bool isCAbi) const
{
    ABIArgInfo info;
    info.origType = llvmTy;
    if (!ty || ty->isUnit() || ty->isVoid())
    {
        info.kind = ABIArgInfo::Kind::Ignore;
        return info;
    }
    if (!isCAbi)
    {
        info.kind = ABIArgInfo::Kind::Direct;
        return info;
    }
    if (!ty->isAggregate())
    {
        info.kind = ABIArgInfo::Kind::Direct;
        info.ext = narrowExtKind(ty);
        return info;
    }

    uint64_t size = layout_.sizeOf(ty);
    uint64_t align = layout_.alignOf(ty);
    info.align = align;

    if (target_.isSysVX86_64())
    {
        if (size == 0)
        {
            info.kind = ABIArgInfo::Kind::Ignore;
            return info;
        }
        if (size > 16)
        {
            info.kind = ABIArgInfo::Kind::IndirectSRet;
            return info;
        }
        SysVClass lo = SysVClass::NoClass, hi = SysVClass::NoClass;
        classifySysVRecursive(ty, 0, lo, hi);
        if (lo == SysVClass::Memory || hi == SysVClass::Memory)
        {
            info.kind = ABIArgInfo::Kind::IndirectSRet;
            return info;
        }
        if (lo == SysVClass::NoClass && hi == SysVClass::NoClass)
        {
            info.kind = ABIArgInfo::Kind::Ignore;
            return info;
        }
        if (lo == SysVClass::NoClass)
        {
            info.kind = ABIArgInfo::Kind::IndirectSRet;
            return info;
        }
        if (hi == SysVClass::NoClass)
        {
            info.kind = ABIArgInfo::Kind::Coerce;
            info.coerceType = eightbyteLLVMType(lo, std::min<uint64_t>(size, 8), ctx);
            return info;
        }
        auto *loTy = eightbyteLLVMType(lo, 8, ctx);
        auto *hiTy = eightbyteLLVMType(hi, size - 8, ctx);
        info.kind = ABIArgInfo::Kind::Coerce;
        info.coerceType = llvm::StructType::get(ctx, {loTy, hiTy});
        return info;
    }

    if (target_.isWin64())
    {
        if (size == 0)
        {
            info.kind = ABIArgInfo::Kind::Ignore;
            return info;
        }
        if (llvm::Type *intTy = win64CoerceIntType(size, ctx))
        {
            info.kind = ABIArgInfo::Kind::Coerce;
            info.coerceType = intTy;
            return info;
        }
        info.kind = ABIArgInfo::Kind::IndirectSRet;
        return info;
    }

    info.kind = ABIArgInfo::Kind::Direct;
    return info;
}

void TargetABI::emitVaStart(llvm::IRBuilder<> &builder, llvm::Module &mod, llvm::Value *apPtr) const
{
    auto *ptrTy = builder.getPtrTy(0);
    auto *fn = llvm::Intrinsic::getOrInsertDeclaration(&mod, llvm::Intrinsic::vastart, {ptrTy});
    builder.CreateCall(fn, {apPtr});
}

void TargetABI::emitVaCopy(llvm::IRBuilder<> &builder, llvm::Module &mod, llvm::Value *dstPtr,
                           llvm::Value *srcPtr) const
{
    auto *ptrTy = builder.getPtrTy(0);
    auto *fn = llvm::Intrinsic::getOrInsertDeclaration(&mod, llvm::Intrinsic::vacopy, {ptrTy});
    builder.CreateCall(fn, {dstPtr, srcPtr});
}

void TargetABI::emitVaEnd(llvm::IRBuilder<> &builder, llvm::Module &mod, llvm::Value *apPtr) const
{
    auto *ptrTy = builder.getPtrTy(0);
    auto *fn = llvm::Intrinsic::getOrInsertDeclaration(&mod, llvm::Intrinsic::vaend, {ptrTy});
    builder.CreateCall(fn, {apPtr});
}

llvm::Value *TargetABI::emitVaArg(llvm::IRBuilder<> &builder, llvm::Module &mod, llvm::Value *apPtr, TypePtr targetTy,
                                  llvm::Type *llvmTargetTy) const
{
    (void)mod;
    auto &ctx = builder.getContext();
    if (!target_.isSysVX86_64())
    {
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

    bool isSSE = (lo == SysVClass::SSE && hi == SysVClass::NoClass);
    bool isSingleGP = (lo == SysVClass::Integer && hi == SysVClass::NoClass);
    bool isTwoGP = (lo == SysVClass::Integer && hi == SysVClass::Integer);
    bool isTwoSSE = (lo == SysVClass::SSE && hi == SysVClass::SSE);
    bool isMixedTwoReg =
        ((lo == SysVClass::Integer && hi == SysVClass::SSE) || (lo == SysVClass::SSE && hi == SysVClass::Integer));

    auto *inRegBB = llvm::BasicBlock::Create(ctx, "vaarg.in_reg", fn);
    auto *inMemBB = llvm::BasicBlock::Create(ctx, "vaarg.in_mem", fn);
    auto *endBB = llvm::BasicBlock::Create(ctx, "vaarg.end", fn);

    llvm::Value *regAddrVal = nullptr;
    if (isSingleGP || isSSE || isTwoGP)
    {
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
        llvm::Value *rawRegAddr = builder.CreateGEP(i8Ty, regSaveArea, curOff, "reg_addr");
        if ((isSingleGP || isSSE) && size > 8)
        {
            // Single eightbyte carrying trailing padding (e.g. alignas(16) { u64 }):
            // copy only 8 bytes into a zeroed temp slot so we never read past reg_save_area.
            llvm::IRBuilder<> entryTmp(&fn->getEntryBlock(), fn->getEntryBlock().begin());
            auto *tmpSlot = entryTmp.CreateAlloca(llvmTargetTy, nullptr, "vaarg.pad1");
            tmpSlot->setAlignment(llvm::Align(std::max<uint64_t>(8, layout_.alignOf(targetTy))));
            builder.CreateAlignedStore(llvm::Constant::getNullValue(llvmTargetTy), tmpSlot,
                                       llvm::Align(std::max<uint64_t>(8, layout_.alignOf(targetTy))));
            builder.CreateMemCpy(tmpSlot, llvm::Align(8), rawRegAddr, llvm::Align(8), 8);
            regAddrVal = tmpSlot;
        }
        else
        {
            regAddrVal = rawRegAddr;
        }
        auto *nextOff = builder.CreateAdd(curOff, llvm::ConstantInt::get(i32Ty, step), "next_off");
        builder.CreateStore(nextOff, offPtr);
        builder.CreateBr(endBB);
    }
    else if (isTwoSSE)
    {
        // Two SSE eightbytes (e.g. struct { f64, f64 } or Vec3/Vec4): each XMM save slot is 16 bytes wide!
        auto *fpOffPtr = builder.CreateStructGEP(vaTagTy, apPtr, 1, "fp_offset_p");
        auto *fpOff = builder.CreateLoad(i32Ty, fpOffPtr, "fp_offset");
        auto *fitsInReg = builder.CreateICmpULE(fpOff, llvm::ConstantInt::get(i32Ty, 144u), "two_sse_fits");
        builder.CreateCondBr(fitsInReg, inRegBB, inMemBB);

        builder.SetInsertPoint(inRegBB);
        auto *regSaveAreaPtr = builder.CreateStructGEP(vaTagTy, apPtr, 3, "reg_save_area_p");
        auto *regSaveArea = builder.CreateLoad(ptrTy, regSaveAreaPtr, "reg_save_area");
        llvm::Value *loAddr = builder.CreateGEP(i8Ty, regSaveArea, fpOff, "fp_lo_addr");
        llvm::Value *hiAddr = builder.CreateGEP(
            i8Ty, regSaveArea, builder.CreateAdd(fpOff, llvm::ConstantInt::get(i32Ty, 16u)), "fp_hi_addr");
        llvm::Value *loVal = builder.CreateAlignedLoad(i64Ty, loAddr, llvm::Align(8), "fp_lo");
        llvm::Value *hiVal = builder.CreateAlignedLoad(i64Ty, hiAddr, llvm::Align(8), "fp_hi");
        llvm::IRBuilder<> entryTmp(&fn->getEntryBlock(), fn->getEntryBlock().begin());
        auto *tmpSlot = entryTmp.CreateAlloca(llvm::ArrayType::get(i64Ty, 2), nullptr, "vaarg.twosse");
        tmpSlot->setAlignment(llvm::Align(8));
        auto *slotLo = builder.CreateGEP(i64Ty, tmpSlot, builder.getInt64(0), "twosse.lo");
        auto *slotHi = builder.CreateGEP(i64Ty, tmpSlot, builder.getInt64(1), "twosse.hi");
        builder.CreateAlignedStore(loVal, slotLo, llvm::Align(8));
        builder.CreateAlignedStore(hiVal, slotHi, llvm::Align(8));
        builder.CreateStore(builder.CreateAdd(fpOff, llvm::ConstantInt::get(i32Ty, 32u)), fpOffPtr);
        regAddrVal = tmpSlot;
        builder.CreateBr(endBB);
    }
    else if (isMixedTwoReg)
    {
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
    }
    else
    {
        // Memory class (> 16B or unaligned field) — jump straight to overflow_arg_area
        builder.CreateBr(inMemBB);
        inRegBB->eraseFromParent();
    }

    // Overflow stack argument area path
    builder.SetInsertPoint(inMemBB);
    auto *ovfPtr = builder.CreateStructGEP(vaTagTy, apPtr, 2, "overflow_arg_area_p");
    auto *ovfArea = builder.CreateLoad(ptrTy, ovfPtr, "overflow_arg_area");
    llvm::Value *alignedAddr = ovfArea;
    if (align > 8)
    {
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
    if (regAddrVal)
    {
        auto *phi = builder.CreatePHI(ptrTy, 2, "vaarg.addr");
        phi->addIncoming(regAddrVal, inRegBB);
        phi->addIncoming(alignedAddr, inMemBB);
        addr = phi;
    }

    uint64_t loadAlign = std::min<uint64_t>(8, std::max<uint64_t>(1, layout_.alignOf(targetTy)));
    return builder.CreateAlignedLoad(llvmTargetTy, addr, llvm::Align(loadAlign), "vaarg.val");
}

} // namespace krust
