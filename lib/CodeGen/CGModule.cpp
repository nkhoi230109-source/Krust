#include "krust/CodeGen/CGModule.h"

#include <llvm/ADT/SmallString.h>
#include <llvm/IR/Attributes.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/GlobalVariable.h>

#include <algorithm>
#include <cstdint>
#include <unordered_set>

namespace krust
{

CGModule::CGModule(llvm::LLVMContext &llvmCtx, llvm::Module &mod, const TargetInfo &target, LayoutCalculator &layout,
                   DiagnosticsEngine &diags)
    : ctx_(llvmCtx), mod_(mod), builder_(llvmCtx), target_(target), layout_(layout), diags_(diags), abi_(target, layout)
{}

// ---------------------------------------------------------------------------
// Type Lowering
// ---------------------------------------------------------------------------

llvm::StructType *CGModule::getOrCreateAggregateType(TypePtr aggTy)
{
    if (!aggTy || !aggTy->isAggregate())
        return nullptr;
    if (auto it = aggTypes_.find(aggTy); it != aggTypes_.end())
    {
        return it->second;
    }

    std::string key = aggTy->mangledName.empty() ? aggTy->nominalName : aggTy->mangledName;
    // Create opaque struct first to support self-referential pointer fields
    auto *st = llvm::StructType::create(ctx_, key);
    aggTypes_[aggTy] = st;

    if (aggTy->isOpaqueAggregate())
    {
        return st;
    }

    auto layOpt = layout_.computeRecordLayout(aggTy);
    if (!layOpt)
    {
        st->setBody({});
        return st;
    }
    const RecordLayout &lay = *layOpt;

    if (aggTy->isUnion())
    {
        // Represent union as aligned integer array covering exact byte size
        llvm::Type *unitTy = llvm::Type::getInt8Ty(ctx_);
        uint64_t unitSz = 1;
        if (lay.align >= 8 && lay.size % 8 == 0)
        {
            unitTy = llvm::Type::getInt64Ty(ctx_);
            unitSz = 8;
        }
        else if (lay.align >= 4 && lay.size % 4 == 0)
        {
            unitTy = llvm::Type::getInt32Ty(ctx_);
            unitSz = 4;
        }
        else if (lay.align >= 2 && lay.size % 2 == 0)
        {
            unitTy = llvm::Type::getInt16Ty(ctx_);
            unitSz = 2;
        }
        uint64_t count = (lay.size + unitSz - 1) / unitSz;
        st->setBody({llvm::ArrayType::get(unitTy, std::max<uint64_t>(1, count))}, /*isPacked=*/true);
        std::vector<uint32_t> fidxs(aggTy->unionDecl->fields.size(), 0);
        aggFieldMap_[aggTy] = std::move(fidxs);
        return st;
    }

    // Struct: emit packed LLVM struct with explicit [N x i8] padding fields matching LayoutCalculator exactly
    const auto &fields = aggTy->structDecl->fields;
    const auto &gparams = aggTy->structDecl->genericParams;
    std::vector<llvm::Type *> body;
    std::vector<uint32_t> fieldMap;
    fieldMap.reserve(fields.size());

    uint64_t curOffset = 0;
    for (size_t i = 0; i < fields.size(); ++i)
    {
        uint64_t foff = lay.fieldOffsets[i];
        if (foff > curOffset)
        {
            body.push_back(llvm::ArrayType::get(llvm::Type::getInt8Ty(ctx_), foff - curOffset));
            curOffset = foff;
        }
        TypePtr fty = fields[i].resolvedType;
        if (!gparams.empty() && !aggTy->genericArgs.empty())
        {
            fty = layout_.substituteFieldType(fty, gparams, aggTy->genericArgs);
        }
        fieldMap.push_back(static_cast<uint32_t>(body.size()));
        body.push_back(toLLVMType(fty));
        curOffset += lay.fieldSizes[i];
    }
    if (lay.size > curOffset)
    {
        body.push_back(llvm::ArrayType::get(llvm::Type::getInt8Ty(ctx_), lay.size - curOffset));
    }
    st->setBody(body, /*isPacked=*/true);
    aggFieldMap_[aggTy] = std::move(fieldMap);
    return st;
}

llvm::Type *CGModule::toLLVMType(TypePtr ty)
{
    if (!ty)
        return llvm::Type::getVoidTy(ctx_);
    switch (ty->kind)
    {
    case TypeKind::Error:
    case TypeKind::Unit:
    case TypeKind::Void:
        return llvm::Type::getVoidTy(ctx_);
    case TypeKind::Bool:
        return llvm::Type::getInt1Ty(ctx_);
    case TypeKind::Int: {
        uint16_t bw = ty->isPtrSized ? static_cast<uint16_t>(target_.pointerBits()) : ty->bitWidth;
        return llvm::Type::getIntNTy(ctx_, bw);
    }
    case TypeKind::Float:
        return ty->bitWidth == 32 ? llvm::Type::getFloatTy(ctx_) : llvm::Type::getDoubleTy(ctx_);
    case TypeKind::VaList:
        return abi_.getLLVMVaListType(ctx_);
    case TypeKind::Ptr:
    case TypeKind::FnPtr:
        return llvm::PointerType::get(ctx_, 0);
    case TypeKind::Array:
        return llvm::ArrayType::get(toLLVMType(ty->elemType), ty->arrayLen);
    case TypeKind::Enum:
        return ty->enumDecl && ty->enumDecl->resolvedUnderlyingType ? toLLVMType(ty->enumDecl->resolvedUnderlyingType)
                                                                    : llvm::Type::getInt32Ty(ctx_);
    case TypeKind::Struct:
    case TypeKind::Union:
        return getOrCreateAggregateType(ty);
    case TypeKind::GenericParam:
    case TypeKind::TypeVar:
        return llvm::Type::getInt8Ty(ctx_);
    }
    return llvm::Type::getVoidTy(ctx_);
}

// By-value aggregates are only lowered for x86_64 (System V and Win64). Elsewhere LLVM's default
// lowering does not match the platform C ABI, so refuse instead of emitting wrong code.
void CGModule::requireAggregateAbiSupport(TypePtr ty)
{
    if (!ty || !ty->isAggregate() || reportedUnsupportedAbi_)
        return;
    if (target_.triple().getArch() == llvm::Triple::x86_64)
        return;
    reportedUnsupportedAbi_ = true;
    diags_.error(DiagID::UnsupportedTargetAbi, SourceRange{},
                 "passing or returning '" + ty->toString() + "' by value through the C ABI is not supported for target '" +
                     target_.tripleString() + "'; pass a pointer instead");
}

llvm::FunctionType *CGModule::createLLVMFunctionType(TypePtr retTy, const std::vector<TypePtr> &paramTys,
                                                     bool isVariadic, bool isCAbi,
                                                     std::vector<ABIArgInfo> &outParamInfos, ABIArgInfo &outRetInfo,
                                                     SysVRegState *outRegs)
{
    if (isCAbi)
    {
        requireAggregateAbiSupport(retTy);
        for (TypePtr pty : paramTys)
            requireAggregateAbiSupport(pty);
    }

    llvm::Type *llvmRetOrig = toLLVMType(retTy);
    outRetInfo = abi_.classifyReturn(retTy, llvmRetOrig, ctx_, isCAbi);

    SysVRegState regs;
    std::vector<llvm::Type *> llvmParams;
    llvm::Type *llvmRet = llvm::Type::getVoidTy(ctx_);
    if (outRetInfo.kind == ABIArgInfo::Kind::IndirectSRet)
    {
        llvmParams.push_back(llvm::PointerType::get(ctx_, 0));
        llvmRet = llvm::Type::getVoidTy(ctx_);
        if (target_.isSysVX86_64() && regs.freeIntRegs > 0)
            regs.freeIntRegs -= 1;
    }
    else if (outRetInfo.kind == ABIArgInfo::Kind::Coerce)
    {
        llvmRet = outRetInfo.coerceType;
    }
    else if (outRetInfo.kind == ABIArgInfo::Kind::Direct)
    {
        llvmRet = llvmRetOrig;
    }

    outParamInfos.clear();
    outParamInfos.reserve(paramTys.size());
    for (TypePtr pty : paramTys)
    {
        llvm::Type *orig = toLLVMType(pty);
        ABIArgInfo pi = abi_.classifyParam(pty, orig, ctx_, isCAbi, isCAbi ? &regs : nullptr);
        outParamInfos.push_back(pi);
        if (pi.kind == ABIArgInfo::Kind::Ignore)
            continue;
        if (pi.kind == ABIArgInfo::Kind::IndirectByVal)
        {
            llvmParams.push_back(llvm::PointerType::get(ctx_, 0));
        }
        else if (pi.kind == ABIArgInfo::Kind::Coerce)
        {
            llvmParams.push_back(pi.coerceType);
        }
        else
        {
            llvmParams.push_back(orig);
        }
    }

    if (outRegs)
        *outRegs = regs;
    return llvm::FunctionType::get(llvmRet, llvmParams, isVariadic);
}

// ---------------------------------------------------------------------------
// Translation Unit Emission
// ---------------------------------------------------------------------------

void CGModule::emitAggregateTypes(const TranslationUnit &tu)
{
    for (Decl *d : tu.decls)
    {
        if (d->kind == DeclKind::Struct && !d->structDecl->isGeneric())
        {
            getOrCreateAggregateType(d->structDecl->resolvedType);
        }
        else if (d->kind == DeclKind::Union && !d->unionDecl->isGeneric())
        {
            getOrCreateAggregateType(d->unionDecl->resolvedType);
        }
    }
    for (TypePtr agg : tu.instantiatedAggregates)
    {
        getOrCreateAggregateType(agg);
    }
}

void CGModule::declareStatic(const StaticDecl *sd)
{
    if (globals_.count(sd->symbolName))
        return;
    llvm::Type *ty = toLLVMType(sd->resolvedType);
    auto linkage = sd->attrs.isLocal ? llvm::GlobalValue::InternalLinkage : llvm::GlobalValue::ExternalLinkage;
    auto *gv = new llvm::GlobalVariable(mod_, ty, /*isConstant=*/false, linkage, nullptr, sd->symbolName);
    gv->setAlignment(llvm::Align(layout_.alignOf(sd->resolvedType)));
    if (sd->attrs.isThreadLocal)
    {
        gv->setThreadLocal(true);
    }
    globals_[sd->symbolName] = gv;
}

llvm::Constant *CGModule::emitStaticScalar(const Expr *e, TypePtr ty)
{
    llvm::Type *llTy = toLLVMType(ty);
    const bool isFloatValue = e->staticValueKind == Expr::StaticValueKind::Float;
    if (llTy->isFloatingPointTy())
    {
        double v = e->staticFloat;
        if (!isFloatValue)
        {
            v = e->staticValueKind == Expr::StaticValueKind::Int
                    ? static_cast<double>(static_cast<KrustI128>(e->staticBits))
                    : static_cast<double>(e->staticBits);
        }
        return llvm::ConstantFP::get(llTy, v);
    }
    if (isFloatValue)
        return nullptr;
    llvm::APInt bits(128, llvm::ArrayRef<uint64_t>{static_cast<uint64_t>(e->staticBits),
                                                   static_cast<uint64_t>(e->staticBits >> 64)});
    if (llTy->isPointerTy())
    {
        if (e->staticBits == 0)
            return llvm::ConstantPointerNull::get(llvm::cast<llvm::PointerType>(llTy));
        auto *intTy = llvm::Type::getIntNTy(ctx_, target_.pointerBits());
        return llvm::ConstantExpr::getIntToPtr(llvm::ConstantInt::get(intTy, bits.trunc(target_.pointerBits())), llTy);
    }
    if (ty->isBool())
        return llvm::ConstantInt::get(llvm::Type::getInt8Ty(ctx_), e->staticBits != 0 ? 1 : 0);
    if (llTy->isIntegerTy())
        return llvm::ConstantInt::get(llTy, bits.zextOrTrunc(llTy->getIntegerBitWidth()));
    return nullptr;
}

// Builds a constant with the same size and field offsets as `ty`. Its LLVM type can differ from
// toLLVMType(ty) (unions, anonymous members), so aggregates are emitted as packed literal structs.
llvm::Constant *CGModule::emitStaticInit(const Expr *e, TypePtr ty)
{
    if (!e || !ty)
        return nullptr;
    if (e->staticValueKind != Expr::StaticValueKind::None)
        return emitStaticScalar(e, ty);

    auto *i8Ty = llvm::Type::getInt8Ty(ctx_);
    auto padding = [&](uint64_t bytes) -> llvm::Constant * {
        return llvm::ConstantAggregateZero::get(llvm::ArrayType::get(i8Ty, bytes));
    };

    switch (e->kind)
    {
    case ExprKind::Paren:
    case ExprKind::Cast:
        return emitStaticInit(e->lhs, ty);
    case ExprKind::Null:
        return llvm::ConstantPointerNull::get(llvm::PointerType::get(ctx_, 0));
    case ExprKind::CStringLit:
        return llvm::cast<llvm::Constant>(emitCString(e->strVal));
    case ExprKind::Path: {
        if (e->bindingKind != BindingKind::Function)
            return nullptr;
        if (auto it = functions_.find(e->resolvedCalleeSymbol); it != functions_.end())
            return it->second;
        if (e->resolvedDecl)
        {
            auto *fn = static_cast<const FnDecl *>(e->resolvedDecl);
            if (auto it = functions_.find(fn->symbolName); it != functions_.end())
                return it->second;
        }
        return nullptr;
    }
    case ExprKind::ArrayInit:
    case ExprKind::ArrayRepeat: {
        if (!ty->isArray())
            return nullptr;
        const bool repeat = e->kind == ExprKind::ArrayRepeat;
        std::vector<llvm::Constant *> items;
        const uint64_t count = repeat ? ty->arrayLen : e->elements.size();
        llvm::Constant *repeated = repeat ? emitStaticInit(e->lhs, ty->elemType) : nullptr;
        if (repeat && !repeated)
            return nullptr;
        if (repeat && repeated->isNullValue())
            return llvm::ConstantAggregateZero::get(llvm::ArrayType::get(repeated->getType(), count));
        for (uint64_t i = 0; i < count; ++i)
        {
            llvm::Constant *item = repeat ? repeated : emitStaticInit(e->elements[i], ty->elemType);
            if (!item)
                return nullptr;
            items.push_back(item);
        }
        bool uniform = std::all_of(items.begin(), items.end(),
                                   [&](llvm::Constant *c) { return c->getType() == items[0]->getType(); });
        if (uniform)
            return llvm::ConstantArray::get(llvm::ArrayType::get(items[0]->getType(), items.size()), items);
        return llvm::ConstantStruct::getAnon(ctx_, items, /*Packed=*/true);
    }
    case ExprKind::StructInit: {
        std::vector<std::pair<uint64_t, llvm::Constant *>> parts;
        for (const auto &fi : e->fieldInits)
        {
            // Walk the field path (anonymous members nest) to find the byte offset and field type.
            std::vector<uint32_t> path = fi.resolvedFieldPath;
            if (path.empty())
                path.push_back(fi.resolvedFieldIdx);
            TypePtr cur = ty;
            uint64_t offset = 0;
            for (uint32_t idx : path)
            {
                auto lay = layout_.computeRecordLayout(cur);
                if (!lay || idx >= lay->fieldOffsets.size())
                    return nullptr;
                offset += lay->fieldOffsets[idx];
                const auto &fields = cur->isStruct() ? cur->structDecl->fields : cur->unionDecl->fields;
                const auto &params =
                    cur->isStruct() ? cur->structDecl->genericParams : cur->unionDecl->genericParams;
                TypePtr next = fields[idx].resolvedType;
                if (!params.empty() && !cur->genericArgs.empty())
                    next = layout_.substituteFieldType(next, params, cur->genericArgs);
                cur = next;
            }
            llvm::Constant *value = emitStaticInit(fi.value, cur);
            if (!value)
                return nullptr;
            parts.push_back({offset, value});
        }
        std::sort(parts.begin(), parts.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        std::vector<llvm::Constant *> body;
        uint64_t at = 0;
        for (const auto &[offset, value] : parts)
        {
            if (offset > at)
                body.push_back(padding(offset - at));
            body.push_back(value);
            at = offset + mod_.getDataLayout().getTypeAllocSize(value->getType());
        }
        uint64_t size = layout_.sizeOf(ty);
        if (size > at)
            body.push_back(padding(size - at));
        return llvm::ConstantStruct::getAnon(ctx_, body, /*Packed=*/true);
    }
    default:
        return nullptr;
    }
}

void CGModule::emitStaticDef(const StaticDecl *sd)
{
    if (sd->isExtern || sd->isImported)
        return;
    auto *gv = globals_[sd->symbolName];
    if (!gv)
        return;
    if (!sd->initExpr)
    {
        gv->setInitializer(llvm::Constant::getNullValue(gv->getValueType()));
        return;
    }
    llvm::Constant *init = emitStaticInit(sd->initExpr, sd->resolvedType);
    if (!init)
    {
        diags_.error(DiagID::InvalidConstExpr, sd->initExpr->range,
                     "cannot evaluate the initializer of static '" + sd->name + "' at compile time");
        return;
    }
    if (init->getType() != gv->getValueType())
    {
        // Same layout, different LLVM type: rebuild the global around the initializer's type.
        auto *replacement = new llvm::GlobalVariable(mod_, init->getType(), gv->isConstant(), gv->getLinkage(),
                                                     nullptr, "", gv, gv->getThreadLocalMode());
        replacement->setAlignment(gv->getAlign());
        replacement->takeName(gv);
        gv->replaceAllUsesWith(replacement);
        gv->eraseFromParent();
        gv = replacement;
        globals_[sd->symbolName] = gv;
    }
    gv->setInitializer(init);
}

void CGModule::declareFn(const FnDecl *fn)
{
    if (fn->isGeneric())
        return;
    if (functions_.count(fn->symbolName))
        return;
    if (auto *existing = mod_.getFunction(fn->symbolName))
    {
        functions_[fn->symbolName] = existing;
        return;
    }

    std::vector<TypePtr> paramTys;
    for (const auto &p : fn->params)
        paramTys.push_back(p.resolvedType);
    bool isCAbi = (fn->abi == AbiKind::C || fn->isExtern);
    std::vector<ABIArgInfo> paramInfos;
    ABIArgInfo retInfo;
    auto *fnTy = createLLVMFunctionType(fn->resolvedRetType, paramTys, fn->isVariadic, isCAbi, paramInfos, retInfo);
    // The C runtime reads main's return value, so a unit-returning main must still return an int.
    if (!fn->isExtern && fn->symbolName == "main" && fn->resolvedRetType && fn->resolvedRetType->isUnit())
        fnTy = llvm::FunctionType::get(llvm::Type::getInt32Ty(ctx_), fnTy->params(), fnTy->isVarArg());

    llvm::GlobalValue::LinkageTypes linkage = llvm::GlobalValue::ExternalLinkage;
    if (fn->isExtern || fn->isImported)
    {
        linkage = llvm::GlobalValue::ExternalLinkage;
    }
    else if (fn->attrs.isLocal)
    {
        linkage = llvm::GlobalValue::InternalLinkage;
    }
    else if (fn->isMonomorphized)
    {
        linkage = llvm::GlobalValue::LinkOnceODRLinkage;
    }

    auto *llvmFn = llvm::Function::Create(fnTy, linkage, fn->symbolName, &mod_);
    if (isCAbi)
        llvmFn->setCallingConv(llvm::CallingConv::C);
    if (fn->attrs.isInline)
        llvmFn->addFnAttr(llvm::Attribute::AlwaysInline);
    if (fn->attrs.isNoInline)
        llvmFn->addFnAttr(llvm::Attribute::NoInline);

    // Functions that can return more than once. Without this LLVM may optimize across the second return.
    if (fn->isExtern)
    {
        static const std::unordered_set<std::string> returnsTwice = {"setjmp",      "_setjmp",    "sigsetjmp",
                                                                     "__sigsetjmp", "savectx",    "vfork",
                                                                     "getcontext"};
        if (returnsTwice.count(fn->symbolName))
            llvmFn->addFnAttr(llvm::Attribute::ReturnsTwice);
    }

    // Attach sret / byval / zeroext / signext attributes
    if (retInfo.ext == ABIArgInfo::ExtKind::ZExt)
        llvmFn->addRetAttr(llvm::Attribute::ZExt);
    else if (retInfo.ext == ABIArgInfo::ExtKind::SExt)
        llvmFn->addRetAttr(llvm::Attribute::SExt);

    size_t llvmIdx = 0;
    if (retInfo.kind == ABIArgInfo::Kind::IndirectSRet)
    {
        auto *arg = llvmFn->getArg(llvmIdx++);
        arg->addAttr(llvm::Attribute::getWithStructRetType(ctx_, retInfo.origType));
        arg->addAttr(llvm::Attribute::getWithAlignment(ctx_, llvm::Align(std::max<uint64_t>(1, retInfo.align))));
    }
    for (size_t i = 0; i < paramInfos.size(); ++i)
    {
        if (paramInfos[i].kind == ABIArgInfo::Kind::Ignore)
            continue;
        auto *arg = llvmFn->getArg(llvmIdx++);
        if (paramInfos[i].kind == ABIArgInfo::Kind::IndirectByVal)
        {
            arg->addAttr(llvm::Attribute::getWithByValType(ctx_, paramInfos[i].origType));
            arg->addAttr(
                llvm::Attribute::getWithAlignment(ctx_, llvm::Align(std::max<uint64_t>(1, paramInfos[i].align))));
        }
        else if (paramInfos[i].ext == ABIArgInfo::ExtKind::ZExt)
        {
            arg->addAttr(llvm::Attribute::ZExt);
        }
        else if (paramInfos[i].ext == ABIArgInfo::ExtKind::SExt)
        {
            arg->addAttr(llvm::Attribute::SExt);
        }
    }

    functions_[fn->symbolName] = llvmFn;
}

void CGModule::declareMethod(const MethodDecl *m)
{
    if (functions_.count(m->symbolName))
        return;
    if (auto *existing = mod_.getFunction(m->symbolName))
    {
        functions_[m->symbolName] = existing;
        return;
    }
    std::vector<TypePtr> paramTys = m->resolvedFnType->paramTypes;
    std::vector<ABIArgInfo> paramInfos;
    ABIArgInfo retInfo;
    auto *fnTy = createLLVMFunctionType(m->resolvedRetType, paramTys, m->isVariadic, false, paramInfos, retInfo);
    auto linkage = m->isImported ? llvm::GlobalValue::ExternalLinkage
                                 : (m->isMonomorphized ? llvm::GlobalValue::LinkOnceODRLinkage
                                                       : llvm::GlobalValue::ExternalLinkage);
    auto *llvmFn = llvm::Function::Create(fnTy, linkage, m->symbolName, &mod_);
    if (m->attrs.isInline)
        llvmFn->addFnAttr(llvm::Attribute::AlwaysInline);
    if (m->attrs.isNoInline)
        llvmFn->addFnAttr(llvm::Attribute::NoInline);
    functions_[m->symbolName] = llvmFn;
}

llvm::AllocaInst *CGModule::createEntryAlloca(llvm::Function *fn, llvm::Type *ty, uint64_t align,
                                              const std::string &name)
{
    llvm::IRBuilder<> tmp(&fn->getEntryBlock(), fn->getEntryBlock().begin());
    auto *alloca = tmp.CreateAlloca(ty, nullptr, name);
    alloca->setAlignment(llvm::Align(std::max<uint64_t>(1, align)));
    return alloca;
}

void CGModule::emitFnBody(const FnDecl *fn)
{
    if (fn->isGeneric() || fn->isExtern || fn->isImported || !fn->body)
        return;
    auto *llvmFn = functions_[fn->symbolName];
    if (!llvmFn || !llvmFn->empty())
        return;
    emitBodyCommon(llvmFn, fn->resolvedRetType, fn->abi == AbiKind::C, fn->params, nullptr, fn->body);

    if (fn->resolvedRetType->isUnit() && llvmFn->getReturnType()->isIntegerTy(32))
    {
        for (auto &bb : *llvmFn)
        {
            auto *ret = llvm::dyn_cast_or_null<llvm::ReturnInst>(bb.getTerminator());
            if (!ret || ret->getReturnValue())
                continue;
            llvm::IRBuilder<> b(ret);
            b.CreateRet(b.getInt32(0));
            ret->eraseFromParent();
        }
    }
}

void CGModule::emitMethodBody(const MethodDecl *m)
{
    if (m->isImported || !m->body)
        return;
    auto *llvmFn = functions_[m->symbolName];
    if (!llvmFn || !llvmFn->empty())
        return;

    ParamDecl selfParam;
    const ParamDecl *selfPtr = nullptr;
    if (m->receiver == ReceiverKind::SelfValue)
    {
        selfParam.name = "self";
        selfParam.isSelfValue = true;
        selfParam.resolvedType = m->ownerSelfType;
        selfPtr = &selfParam;
    }
    else if (m->receiver == ReceiverKind::SelfPtr)
    {
        selfParam.name = "self";
        selfParam.isSelfPtr = true;
        selfParam.resolvedType = m->resolvedFnType->paramTypes[0];
        selfPtr = &selfParam;
    }
    emitBodyCommon(llvmFn, m->resolvedRetType, false, m->params, selfPtr, m->body);
}

llvm::Value *CGModule::uncoerceAggregateFromCArg(llvm::Value *raw, TypePtr ty, const ABIArgInfo &info)
{
    llvm::Type *origTy = toLLVMType(ty);
    uint64_t origAlign = std::max<uint64_t>(1, layout_.alignOf(ty));
    uint64_t coerceAlign = std::max<uint64_t>(origAlign, mod_.getDataLayout().getABITypeAlign(info.coerceType).value());
    if (info.kind == ABIArgInfo::Kind::Coerce)
    {
        // Store into a coerceType-sized temp and copy min(sizeof(T), storeSize(coerceType)) bytes
        // into a zeroed origType slot so odd/padded structs never read or write out of bounds.
        auto *tmp = createEntryAlloca(curFn_, info.coerceType, coerceAlign, "arg.uncoerce.tmp");
        builder_.CreateAlignedStore(raw, tmp, llvm::Align(coerceAlign));
        auto *slot = createEntryAlloca(curFn_, origTy, origAlign, "arg.uncoerce");
        builder_.CreateAlignedStore(llvm::Constant::getNullValue(origTy), slot, llvm::Align(origAlign));
        uint64_t sz = layout_.sizeOf(ty);
        uint64_t coerceSz = mod_.getDataLayout().getTypeStoreSize(info.coerceType);
        uint64_t copySz = std::min(sz, coerceSz);
        uint64_t copyAlign = std::min(origAlign, coerceAlign);
        builder_.CreateMemCpy(slot, llvm::Align(copyAlign), tmp, llvm::Align(copyAlign), copySz);
        return builder_.CreateAlignedLoad(origTy, slot, llvm::Align(origAlign));
    }
    return raw;
}

llvm::Value *CGModule::coerceAggregateForCArg(llvm::Value *val, TypePtr ty, const ABIArgInfo &info)
{
    llvm::Type *origTy = toLLVMType(ty);
    uint64_t origAlign = std::max<uint64_t>(1, layout_.alignOf(ty));
    auto *slot = createEntryAlloca(curFn_, origTy, origAlign, "arg.coerce");
    builder_.CreateAlignedStore(val, slot, llvm::Align(origAlign));
    if (info.kind == ABIArgInfo::Kind::IndirectByVal)
    {
        return slot;
    }
    // Zero-init a coerceType-sized temp and copy min(sizeof(T), storeSize(coerceType)) bytes
    // so odd/padded structs (e.g. 3-byte -> i32, alignas(16) { u64 } -> i64) never overflow.
    uint64_t coerceAlign = std::max<uint64_t>(origAlign, mod_.getDataLayout().getABITypeAlign(info.coerceType).value());
    auto *tmp = createEntryAlloca(curFn_, info.coerceType, coerceAlign, "arg.coerce.tmp");
    builder_.CreateAlignedStore(llvm::Constant::getNullValue(info.coerceType), tmp, llvm::Align(coerceAlign));
    uint64_t sz = layout_.sizeOf(ty);
    uint64_t coerceSz = mod_.getDataLayout().getTypeStoreSize(info.coerceType);
    uint64_t copySz = std::min(sz, coerceSz);
    uint64_t copyAlign = std::min(origAlign, coerceAlign);
    builder_.CreateMemCpy(tmp, llvm::Align(copyAlign), slot, llvm::Align(copyAlign), copySz);
    return builder_.CreateAlignedLoad(info.coerceType, tmp, llvm::Align(coerceAlign));
}

void CGModule::emitBodyCommon(llvm::Function *llvmFn, TypePtr retTy, bool isCAbi, const std::vector<ParamDecl> &params,
                              const ParamDecl *selfParam, const Expr *body)
{
    curFn_ = llvmFn;
    curRetTy_ = retTy;
    curIsCAbi_ = isCAbi;
    curSRetPtr_ = nullptr;
    locals_.clear();
    letSlots_.clear();
    loopStack_.clear();
    curSelfParam_ = selfParam;
    selfParamVal_ = nullptr;

    auto *entryBB = llvm::BasicBlock::Create(ctx_, "entry", llvmFn);
    builder_.SetInsertPoint(entryBB);

    llvm::Type *llvmRetOrig = toLLVMType(retTy);
    curRetInfo_ = abi_.classifyReturn(retTy, llvmRetOrig, ctx_, isCAbi);

    SysVRegState regs;
    size_t argIdx = 0;
    if (curRetInfo_.kind == ABIArgInfo::Kind::IndirectSRet)
    {
        curSRetPtr_ = llvmFn->getArg(argIdx++);
        curSRetPtr_->setName("sret");
        if (target_.isSysVX86_64() && regs.freeIntRegs > 0)
            regs.freeIntRegs -= 1;
    }

    auto bindParam = [&](const ParamDecl &p, const void *keyPtr) {
        llvm::Type *origTy = toLLVMType(p.resolvedType);
        ABIArgInfo pi = abi_.classifyParam(p.resolvedType, origTy, ctx_, isCAbi, isCAbi ? &regs : nullptr);
        if (pi.kind == ABIArgInfo::Kind::Ignore)
            return;
        llvm::Value *incoming = llvmFn->getArg(argIdx++);
        incoming->setName(p.name);
        uint64_t align = std::max<uint64_t>(1, layout_.alignOf(p.resolvedType));
        auto *slot = createEntryAlloca(llvmFn, origTy, align, p.name + ".addr");
        if (pi.kind == ABIArgInfo::Kind::IndirectByVal)
        {
            uint64_t sz = layout_.sizeOf(p.resolvedType);
            builder_.CreateMemCpy(slot, llvm::Align(align), incoming, llvm::Align(align), sz);
        }
        else if (pi.kind == ABIArgInfo::Kind::Coerce)
        {
            uint64_t coerceAlign =
                std::max<uint64_t>(align, mod_.getDataLayout().getABITypeAlign(pi.coerceType).value());
            auto *tmp = createEntryAlloca(llvmFn, pi.coerceType, coerceAlign, p.name + ".coerce");
            builder_.CreateAlignedStore(incoming, tmp, llvm::Align(coerceAlign));
            builder_.CreateAlignedStore(llvm::Constant::getNullValue(origTy), slot, llvm::Align(align));
            uint64_t sz = layout_.sizeOf(p.resolvedType);
            uint64_t coerceSz = mod_.getDataLayout().getTypeStoreSize(pi.coerceType);
            uint64_t copySz = std::min(sz, coerceSz);
            uint64_t copyAlign = std::min(align, coerceAlign);
            builder_.CreateMemCpy(slot, llvm::Align(copyAlign), tmp, llvm::Align(copyAlign), copySz);
        }
        else
        {
            builder_.CreateAlignedStore(incoming, slot, llvm::Align(align));
        }
        locals_[keyPtr] = {slot, p.resolvedType};
    };

    if (selfParam)
    {
        bindParam(*selfParam, selfParam);
        selfParamVal_ = locals_[selfParam].alloca;
    }
    for (const auto &p : params)
    {
        bindParam(p, &p);
    }

    llvm::Value *tailVal = emitBlock(body);
    if (!blockTerminated())
    {
        if (retTy->isUnit() || retTy->isVoid())
        {
            builder_.CreateRetVoid();
        }
        else if (tailVal)
        {
            if (curRetInfo_.kind == ABIArgInfo::Kind::IndirectSRet)
            {
                storeTyped(tailVal, curSRetPtr_, retTy);
                builder_.CreateRetVoid();
            }
            else if (curRetInfo_.kind == ABIArgInfo::Kind::Coerce)
            {
                builder_.CreateRet(coerceAggregateForCArg(tailVal, retTy, curRetInfo_));
            }
            else
            {
                builder_.CreateRet(tailVal);
            }
        }
        else
        {
            builder_.CreateRet(llvm::Constant::getNullValue(llvmFn->getReturnType()));
        }
    }
}

bool CGModule::emitTranslationUnit(const TranslationUnit &tu)
{
    emitAggregateTypes(tu);

    // Declare all statics
    for (Decl *d : tu.decls)
    {
        if (d->kind == DeclKind::Static)
        {
            declareStatic(d->staticDecl);
        }
        else if (d->kind == DeclKind::ExternBlock)
        {
            for (const StaticDecl *sd : d->externBlock->statics)
                declareStatic(sd);
        }
    }
    // Declare all functions and methods
    for (Decl *d : tu.decls)
    {
        if (d->kind == DeclKind::ExternBlock)
        {
            for (const FnDecl *fn : d->externBlock->functions)
                declareFn(fn);
        }
        else if (d->kind == DeclKind::Function)
        {
            declareFn(d->fnDecl);
        }
        else if (d->kind == DeclKind::Impl && d->implBlock->resolvedStruct &&
                 !d->implBlock->resolvedStruct->isGeneric() && d->implBlock->genericParams.empty())
        {
            for (const MethodDecl *m : d->implBlock->methods)
            {
                if (!m->isGeneric())
                    declareMethod(m);
            }
        }
    }
    for (const FnDecl *fn : tu.instantiatedFns)
        declareFn(fn);
    for (const MethodDecl *m : tu.instantiatedMethods)
        declareMethod(m);

    // Static initializers may take the address of functions declared above
    for (Decl *d : tu.decls)
    {
        if (d->kind == DeclKind::Static)
            emitStaticDef(d->staticDecl);
    }

    // Emit bodies
    for (Decl *d : tu.decls)
    {
        if (d->kind == DeclKind::Function)
        {
            emitFnBody(d->fnDecl);
        }
        else if (d->kind == DeclKind::Impl && d->implBlock->resolvedStruct &&
                 !d->implBlock->resolvedStruct->isGeneric() && d->implBlock->genericParams.empty())
        {
            for (const MethodDecl *m : d->implBlock->methods)
            {
                if (!m->isGeneric())
                    emitMethodBody(m);
            }
        }
    }
    for (const FnDecl *fn : tu.instantiatedFns)
        emitFnBody(fn);
    for (const MethodDecl *m : tu.instantiatedMethods)
        emitMethodBody(m);

    return !diags_.hasErrors();
}

// ---------------------------------------------------------------------------
// Load / Store / GEP helpers
// ---------------------------------------------------------------------------

llvm::Value *CGModule::loadTyped(llvm::Value *ptr, TypePtr ty, const std::string &name, uint64_t overrideAlign)
{
    if (!ty || ty->isUnit() || ty->isVoid())
        return nullptr;
    uint64_t align = overrideAlign > 0 ? overrideAlign : std::max<uint64_t>(1, layout_.alignOf(ty));
    return builder_.CreateAlignedLoad(toLLVMType(ty), ptr, llvm::Align(align), name);
}

void CGModule::storeTyped(llvm::Value *val, llvm::Value *ptr, TypePtr ty, uint64_t overrideAlign)
{
    if (!val || !ptr || !ty || ty->isUnit() || ty->isVoid())
        return;
    uint64_t align = overrideAlign > 0 ? overrideAlign : std::max<uint64_t>(1, layout_.alignOf(ty));
    builder_.CreateAlignedStore(val, ptr, llvm::Align(align));
}

llvm::Value *CGModule::fieldGEP(llvm::Value *basePtr, TypePtr aggTy, uint32_t fieldIdx)
{
    if (aggTy->isUnion())
    {
        // Every union member starts at byte offset 0
        return basePtr;
    }
    auto *st = getOrCreateAggregateType(aggTy);
    uint32_t llvmIdx = fieldIdx;
    if (auto it = aggFieldMap_.find(aggTy); it != aggFieldMap_.end() && fieldIdx < it->second.size())
    {
        llvmIdx = it->second[fieldIdx];
    }
    return builder_.CreateStructGEP(st, basePtr, llvmIdx, "field_ptr");
}

llvm::Value *CGModule::fieldGEPPath(llvm::Value *basePtr, TypePtr aggTy, uint32_t fieldIdx,
                                    const std::vector<uint32_t> &path)
{
    if (path.size() <= 1)
    {
        return fieldGEP(basePtr, aggTy, path.empty() ? fieldIdx : path[0]);
    }
    llvm::Value *curPtr = basePtr;
    TypePtr curAgg = aggTy;
    for (size_t i = 0; i < path.size(); ++i)
    {
        curPtr = fieldGEP(curPtr, curAgg, path[i]);
        if (i + 1 < path.size())
        {
            const auto &fs = curAgg->isStruct() ? curAgg->structDecl->fields : curAgg->unionDecl->fields;
            const auto &ps =
                curAgg->isStruct() ? curAgg->structDecl->genericParams : curAgg->unionDecl->genericParams;
            curAgg = layout_.substituteFieldType(fs[path[i]].resolvedType, ps, curAgg->genericArgs);
        }
    }
    return curPtr;
}

llvm::Value *CGModule::emitCString(const std::string &bytes)
{
    if (auto it = cstrings_.find(bytes); it != cstrings_.end())
    {
        return it->second;
    }
    auto *strConst = llvm::ConstantDataArray::getString(ctx_, bytes, /*AddNull=*/true);
    auto *gv = new llvm::GlobalVariable(mod_, strConst->getType(), /*isConstant=*/true,
                                        llvm::GlobalValue::PrivateLinkage, strConst, ".str");
    gv->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);
    gv->setAlignment(llvm::Align(1));
    cstrings_[bytes] = gv;
    return gv;
}

// ---------------------------------------------------------------------------
// Statements & Blocks
// ---------------------------------------------------------------------------

llvm::Value *CGModule::emitBlock(const Expr *blk)
{
    if (!blk)
        return nullptr;
    for (const Stmt *s : blk->stmts)
    {
        if (blockTerminated())
            break;
        emitStmt(s);
    }
    if (blockTerminated())
        return nullptr;
    if (blk->tailExpr)
    {
        return emitExpr(blk->tailExpr);
    }
    return nullptr;
}

void CGModule::emitStmt(const Stmt *s)
{
    if (!s || blockTerminated())
        return;
    switch (s->kind)
    {
    case StmtKind::Empty:
    case StmtKind::ConstItem:
        return;
    case StmtKind::Let: {
        if (s->isWildcard)
        {
            if (s->initExpr)
                emitExpr(s->initExpr);
            return;
        }
        llvm::Type *vty = toLLVMType(s->resolvedVarType);
        llvm::AllocaInst *slot = nullptr;
        if (!s->resolvedVarType->isUnit() && !s->resolvedVarType->isVoid())
        {
            uint64_t align = std::max<uint64_t>(1, layout_.alignOf(s->resolvedVarType));
            slot = createEntryAlloca(curFn_, vty, align, s->varName);
            locals_[s] = {slot, s->resolvedVarType};
            letSlots_[s] = slot;
        }
        if (s->initExpr && slot)
        {
            llvm::Value *initVal = emitExpr(s->initExpr);
            if (initVal && !blockTerminated())
            {
                storeTyped(initVal, slot, s->resolvedVarType);
            }
        }
        else if (s->initExpr)
        {
            emitExpr(s->initExpr);
        }
        return;
    }
    case StmtKind::Return: {
        if (!s->expr || curRetTy_->isUnit() || curRetTy_->isVoid())
        {
            builder_.CreateRetVoid();
            return;
        }
        llvm::Value *rv = emitExpr(s->expr);
        if (blockTerminated())
            return;
        if (curRetInfo_.kind == ABIArgInfo::Kind::IndirectSRet)
        {
            storeTyped(rv, curSRetPtr_, curRetTy_);
            builder_.CreateRetVoid();
        }
        else if (curRetInfo_.kind == ABIArgInfo::Kind::Coerce)
        {
            builder_.CreateRet(coerceAggregateForCArg(rv, curRetTy_, curRetInfo_));
        }
        else
        {
            builder_.CreateRet(rv);
        }
        return;
    }
    case StmtKind::Break: {
        if (loopStack_.empty())
            return;
        auto &target = loopStack_.back();
        if (s->expr && target.breakValSlot)
        {
            llvm::Value *bv = emitExpr(s->expr);
            if (bv && !blockTerminated())
            {
                storeTyped(bv, target.breakValSlot, target.breakType);
            }
        }
        if (!blockTerminated())
            builder_.CreateBr(target.breakBB);
        return;
    }
    case StmtKind::Continue:
        if (!loopStack_.empty())
            builder_.CreateBr(loopStack_.back().continueBB);
        return;
    case StmtKind::Expr:
        emitExpr(s->expr);
        return;
    }
}

// ---------------------------------------------------------------------------
// LValues & Expressions
// ---------------------------------------------------------------------------

llvm::Value *CGModule::emitLValue(const Expr *e)
{
    if (!e)
        return nullptr;
    switch (e->kind)
    {
    case ExprKind::Paren:
        return emitLValue(e->lhs);
    case ExprKind::Path: {
        if (e->bindingKind == BindingKind::Local || e->bindingKind == BindingKind::Param)
        {
            if (auto it = locals_.find(e->resolvedDecl); it != locals_.end())
            {
                return it->second.alloca;
            }
            if (curSelfParam_ && e->path.size() == 1 && e->path[0].name == "self")
            {
                return selfParamVal_;
            }
        }
        if (e->bindingKind == BindingKind::Static && e->resolvedDecl)
        {
            auto *sd = static_cast<const StaticDecl *>(e->resolvedDecl);
            return globals_[sd->symbolName];
        }
        return nullptr;
    }
    case ExprKind::Unary:
        if (e->op == TokenKind::Star)
        {
            return emitExpr(e->lhs);
        }
        return nullptr;
    case ExprKind::Member: {
        llvm::Value *basePtr = e->isArrow ? emitExpr(e->lhs) : emitLValue(e->lhs);
        if (!basePtr)
        {
            // Materialize temporary aggregate for rvalue.field
            llvm::Value *tmpVal = emitExpr(e->lhs);
            if (!tmpVal)
                return nullptr;
            auto *slot = createEntryAlloca(curFn_, toLLVMType(e->resolvedAggregateType),
                                           layout_.alignOf(e->resolvedAggregateType), "agg.tmp");
            storeTyped(tmpVal, slot, e->resolvedAggregateType);
            basePtr = slot;
        }
        return fieldGEPPath(basePtr, e->resolvedAggregateType, e->resolvedIndex, e->resolvedIndexPath);
    }
    case ExprKind::Index: {
        llvm::Value *idx = emitExpr(e->rhs);
        if (!idx)
            return nullptr;
        llvm::Type *ptrIntTy = llvm::Type::getIntNTy(ctx_, target_.pointerBits());
        if (idx->getType()->isIntegerTy() && idx->getType() != ptrIntTy)
        {
            bool idxSigned = e->rhs->resolvedType && e->rhs->resolvedType->isSigned;
            idx = builder_.CreateIntCast(idx, ptrIntTy, idxSigned, "idx.ext");
        }
        llvm::Value *basePtr = nullptr;
        TypePtr elemTy = e->resolvedType;
        if (e->lhs->resolvedType->isPtr())
        {
            basePtr = emitExpr(e->lhs);
            return builder_.CreateGEP(toLLVMType(elemTy), basePtr, idx, "idx_ptr");
        }
        basePtr = emitLValue(e->lhs);
        if (!basePtr)
        {
            llvm::Value *arrVal = emitExpr(e->lhs);
            auto *slot = createEntryAlloca(curFn_, toLLVMType(e->lhs->resolvedType),
                                           layout_.alignOf(e->lhs->resolvedType), "arr.tmp");
            storeTyped(arrVal, slot, e->lhs->resolvedType);
            basePtr = slot;
        }
        return builder_.CreateGEP(toLLVMType(e->lhs->resolvedType), basePtr, {builder_.getInt64(0), idx}, "elem_ptr");
    }
    default:
        return nullptr;
    }
}

llvm::Value *CGModule::emitExpr(const Expr *e)
{
    if (!e || blockTerminated())
        return nullptr;
    switch (e->kind)
    {
    case ExprKind::Paren:
        return emitExpr(e->lhs);
    case ExprKind::IntLit: {
        llvm::Type *ty = toLLVMType(e->resolvedType);
        if (!ty->isIntegerTy())
            ty = builder_.getInt32Ty();
        llvm::APInt ap(ty->getIntegerBitWidth(), llvm::ArrayRef<uint64_t>{static_cast<uint64_t>(e->intVal),
                                                                          static_cast<uint64_t>(e->intVal >> 64)});
        return llvm::ConstantInt::get(ty, ap);
    }
    case ExprKind::FloatLit:
        return llvm::ConstantFP::get(toLLVMType(e->resolvedType), e->floatVal);
    case ExprKind::BoolLit:
        return llvm::ConstantInt::get(builder_.getInt1Ty(), e->boolVal ? 1 : 0);
    case ExprKind::ByteLit:
        return llvm::ConstantInt::get(builder_.getInt8Ty(), e->byteVal);
    case ExprKind::CStringLit:
        return emitCString(e->strVal);
    case ExprKind::Null:
        return llvm::ConstantPointerNull::get(builder_.getPtrTy(0));
    case ExprKind::SizeOf:
    case ExprKind::AlignOf:
    case ExprKind::OffsetOf:
        return llvm::ConstantInt::get(llvm::Type::getIntNTy(ctx_, target_.pointerBits()), e->resolvedConstOffset);
    case ExprKind::Path:
        return emitPath(e);
    case ExprKind::Unary:
        return emitUnary(e);
    case ExprKind::Binary:
        return emitBinary(e);
    case ExprKind::Cast:
        return emitCast(e);
    case ExprKind::Call:
        return emitCall(e);
    case ExprKind::Member:
        return emitMember(e);
    case ExprKind::MethodCall:
        return emitMethodCall(e);
    case ExprKind::Index:
        return emitIndex(e);
    case ExprKind::StructInit:
        return emitStructInit(e);
    case ExprKind::ArrayInit:
        return emitArrayInit(e);
    case ExprKind::ArrayRepeat:
        return emitArrayRepeat(e);
    case ExprKind::Block:
        return emitBlock(e);
    case ExprKind::If:
        return emitIf(e);
    case ExprKind::While:
        return emitWhile(e);
    case ExprKind::Loop:
        return emitLoop(e);
    case ExprKind::Match:
        return emitMatch(e);
    case ExprKind::VaStart: {
        llvm::Value *ap = emitExpr(e->lhs);
        abi_.emitVaStart(builder_, mod_, ap);
        return nullptr;
    }
    case ExprKind::VaCopy: {
        llvm::Value *dst = emitExpr(e->lhs);
        llvm::Value *src = emitExpr(e->rhs);
        abi_.emitVaCopy(builder_, mod_, dst, src);
        return nullptr;
    }
    case ExprKind::VaEnd: {
        llvm::Value *ap = emitExpr(e->lhs);
        abi_.emitVaEnd(builder_, mod_, ap);
        return nullptr;
    }
    case ExprKind::VaArg: {
        llvm::Value *ap = emitExpr(e->lhs);
        TypePtr targetTy = e->resolvedAggregateType;
        requireAggregateAbiSupport(targetTy);
        return abi_.emitVaArg(builder_, mod_, ap, targetTy, toLLVMType(targetTy));
    }
    }
    return nullptr;
}

llvm::Value *CGModule::emitPath(const Expr *e)
{
    switch (e->bindingKind)
    {
    case BindingKind::Local:
    case BindingKind::Param:
    case BindingKind::Static: {
        llvm::Value *ptr = emitLValue(e);
        if (!ptr)
            return nullptr;
        return loadTyped(ptr, e->resolvedType, e->path.back().name);
    }
    case BindingKind::Const: {
        auto *cd = static_cast<const ConstDecl *>(e->resolvedDecl);
        if (cd->resolvedType->isBool())
        {
            return llvm::ConstantInt::get(builder_.getInt1Ty(), cd->resolvedBoolVal ? 1 : 0);
        }
        if (cd->resolvedType->isFloat())
        {
            return llvm::ConstantFP::get(toLLVMType(cd->resolvedType), cd->resolvedFloatVal);
        }
        llvm::Type *ty = toLLVMType(cd->resolvedType);
        llvm::APInt ap(ty->getIntegerBitWidth(),
                       llvm::ArrayRef<uint64_t>{static_cast<uint64_t>(cd->resolvedIntVal),
                                                static_cast<uint64_t>(cd->resolvedIntVal >> 64)});
        return llvm::ConstantInt::get(ty, ap);
    }
    case BindingKind::ConstGeneric: {
        llvm::Type *ty = toLLVMType(e->resolvedType);
        llvm::APInt ap(ty->getIntegerBitWidth(),
                       llvm::ArrayRef<uint64_t>{static_cast<uint64_t>(e->resolvedConstGenericVal),
                                                static_cast<uint64_t>(e->resolvedConstGenericVal >> 64)});
        return llvm::ConstantInt::get(ty, ap);
    }
    case BindingKind::EnumVariant: {
        auto *ed = static_cast<const EnumDecl *>(e->resolvedDecl);
        llvm::Type *ty = toLLVMType(ed->resolvedUnderlyingType);
        return llvm::ConstantInt::get(ty, static_cast<uint64_t>(ed->variants[e->resolvedIndex].resolvedValue),
                                      ed->resolvedUnderlyingType->isSigned);
    }
    case BindingKind::Function:
    case BindingKind::Method: {
        if (!e->resolvedCalleeSymbol.empty())
        {
            if (auto it = functions_.find(e->resolvedCalleeSymbol); it != functions_.end())
            {
                return it->second;
            }
        }
        if (e->bindingKind == BindingKind::Function && e->resolvedDecl)
        {
            auto *fn = static_cast<const FnDecl *>(e->resolvedDecl);
            if (auto it = functions_.find(fn->symbolName); it != functions_.end())
            {
                return it->second;
            }
        }
        return nullptr;
    }
    default:
        return nullptr;
    }
}

llvm::Value *CGModule::emitUnary(const Expr *e)
{
    switch (e->op)
    {
    case TokenKind::Minus: {
        llvm::Value *v = emitExpr(e->lhs);
        if (!v)
            return nullptr;
        return v->getType()->isFloatingPointTy() ? builder_.CreateFNeg(v, "fneg") : builder_.CreateNeg(v, "neg");
    }
    case TokenKind::Bang: {
        llvm::Value *v = emitExpr(e->lhs);
        if (!v)
            return nullptr;
        return builder_.CreateNot(v, "not");
    }
    case TokenKind::Star: {
        llvm::Value *ptr = emitExpr(e->lhs);
        return loadTyped(ptr, e->resolvedType, "deref");
    }
    case TokenKind::Amp:
        return emitLValue(e->lhs);
    default:
        return nullptr;
    }
}

llvm::Value *CGModule::emitAssign(const Expr *e)
{
    llvm::Value *ptr = emitLValue(e->lhs);
    llvm::Value *rhs = emitExpr(e->rhs);
    if (!ptr || !rhs || blockTerminated())
        return nullptr;

    uint64_t accessAlign = e->lhs->resolvedAccessAlign;
    if (e->op == TokenKind::Eq)
    {
        storeTyped(rhs, ptr, e->lhs->resolvedType, accessAlign);
        return nullptr;
    }

    llvm::Value *cur = loadTyped(ptr, e->lhs->resolvedType, "", accessAlign);
    bool isFloat = e->lhs->resolvedType->isFloat();
    bool isSigned = e->lhs->resolvedType->isSigned;
    llvm::Value *res = nullptr;
    switch (e->op)
    {
    case TokenKind::PlusEq:
        res = isFloat ? builder_.CreateFAdd(cur, rhs) : builder_.CreateAdd(cur, rhs);
        break;
    case TokenKind::MinusEq:
        res = isFloat ? builder_.CreateFSub(cur, rhs) : builder_.CreateSub(cur, rhs);
        break;
    case TokenKind::StarEq:
        res = isFloat ? builder_.CreateFMul(cur, rhs) : builder_.CreateMul(cur, rhs);
        break;
    case TokenKind::SlashEq:
        res = isFloat ? builder_.CreateFDiv(cur, rhs)
                      : (isSigned ? builder_.CreateSDiv(cur, rhs) : builder_.CreateUDiv(cur, rhs));
        break;
    case TokenKind::PercentEq:
        res = isFloat ? builder_.CreateFRem(cur, rhs)
                      : (isSigned ? builder_.CreateSRem(cur, rhs) : builder_.CreateURem(cur, rhs));
        break;
    case TokenKind::AmpEq:
        res = builder_.CreateAnd(cur, rhs);
        break;
    case TokenKind::PipeEq:
        res = builder_.CreateOr(cur, rhs);
        break;
    case TokenKind::CaretEq:
        res = builder_.CreateXor(cur, rhs);
        break;
    case TokenKind::ShlEq:
        if (rhs->getType() != cur->getType())
        {
            rhs = builder_.CreateZExtOrTrunc(rhs, cur->getType());
        }
        res = builder_.CreateShl(cur, rhs);
        break;
    case TokenKind::ShrEq:
        if (rhs->getType() != cur->getType())
        {
            rhs = builder_.CreateZExtOrTrunc(rhs, cur->getType());
        }
        res = isSigned ? builder_.CreateAShr(cur, rhs) : builder_.CreateLShr(cur, rhs);
        break;
    default:
        return nullptr;
    }
    storeTyped(res, ptr, e->lhs->resolvedType, accessAlign);
    return nullptr;
}

llvm::Value *CGModule::emitBinary(const Expr *e)
{
    if (isAssignOp(e->op))
        return emitAssign(e);

    // Short-circuit && and ||
    if (e->op == TokenKind::AmpAmp || e->op == TokenKind::PipePipe)
    {
        llvm::Value *lhs = emitExpr(e->lhs);
        if (!lhs || blockTerminated())
            return nullptr;
        auto *lhsBB = builder_.GetInsertBlock();
        auto *rhsBB = llvm::BasicBlock::Create(ctx_, "logic.rhs", curFn_);
        auto *endBB = llvm::BasicBlock::Create(ctx_, "logic.end", curFn_);
        if (e->op == TokenKind::AmpAmp)
        {
            builder_.CreateCondBr(lhs, rhsBB, endBB);
        }
        else
        {
            builder_.CreateCondBr(lhs, endBB, rhsBB);
        }
        builder_.SetInsertPoint(rhsBB);
        llvm::Value *rhs = emitExpr(e->rhs);
        auto *rhsEndBB = builder_.GetInsertBlock();
        bool rhsTerminated = blockTerminated();
        if (!rhsTerminated)
            builder_.CreateBr(endBB);
        builder_.SetInsertPoint(endBB);
        auto *phi = builder_.CreatePHI(builder_.getInt1Ty(), rhsTerminated ? 1 : 2, "logic.res");
        phi->addIncoming(builder_.getInt1(e->op == TokenKind::PipePipe), lhsBB);
        if (rhs && !rhsTerminated)
            phi->addIncoming(rhs, rhsEndBB);
        return phi;
    }

    llvm::Value *lhs = emitExpr(e->lhs);
    llvm::Value *rhs = emitExpr(e->rhs);
    if (!lhs || !rhs)
        return nullptr;

    TypePtr lt = e->lhs->resolvedType;
    bool isFloat = lt->isFloat();
    bool isSigned = lt->isSigned || (lt->isEnum() && lt->enumDecl->resolvedUnderlyingType->isSigned);
    bool isPtr = lt->isPtr();

    switch (e->op)
    {
    case TokenKind::Plus:
        return isFloat ? builder_.CreateFAdd(lhs, rhs) : builder_.CreateAdd(lhs, rhs);
    case TokenKind::Minus:
        return isFloat ? builder_.CreateFSub(lhs, rhs) : builder_.CreateSub(lhs, rhs);
    case TokenKind::Star:
        return isFloat ? builder_.CreateFMul(lhs, rhs) : builder_.CreateMul(lhs, rhs);
    case TokenKind::Slash:
        return isFloat ? builder_.CreateFDiv(lhs, rhs)
                       : (isSigned ? builder_.CreateSDiv(lhs, rhs) : builder_.CreateUDiv(lhs, rhs));
    case TokenKind::Percent:
        return isFloat ? builder_.CreateFRem(lhs, rhs)
                       : (isSigned ? builder_.CreateSRem(lhs, rhs) : builder_.CreateURem(lhs, rhs));
    case TokenKind::Amp:
        return builder_.CreateAnd(lhs, rhs);
    case TokenKind::Pipe:
        return builder_.CreateOr(lhs, rhs);
    case TokenKind::Caret:
        return builder_.CreateXor(lhs, rhs);
    case TokenKind::Shl:
        if (rhs->getType() != lhs->getType())
            rhs = builder_.CreateZExtOrTrunc(rhs, lhs->getType());
        return builder_.CreateShl(lhs, rhs);
    case TokenKind::Shr:
        if (rhs->getType() != lhs->getType())
            rhs = builder_.CreateZExtOrTrunc(rhs, lhs->getType());
        return isSigned ? builder_.CreateAShr(lhs, rhs) : builder_.CreateLShr(lhs, rhs);
    case TokenKind::EqEq:
        if (isFloat)
            return builder_.CreateFCmpOEQ(lhs, rhs);
        return builder_.CreateICmpEQ(lhs, rhs);
    case TokenKind::BangEq:
        if (isFloat)
            return builder_.CreateFCmpUNE(lhs, rhs);
        return builder_.CreateICmpNE(lhs, rhs);
    case TokenKind::Lt:
        if (isFloat)
            return builder_.CreateFCmpOLT(lhs, rhs);
        if (isPtr)
            return builder_.CreateICmpULT(lhs, rhs);
        return isSigned ? builder_.CreateICmpSLT(lhs, rhs) : builder_.CreateICmpULT(lhs, rhs);
    case TokenKind::LtEq:
        if (isFloat)
            return builder_.CreateFCmpOLE(lhs, rhs);
        if (isPtr)
            return builder_.CreateICmpULE(lhs, rhs);
        return isSigned ? builder_.CreateICmpSLE(lhs, rhs) : builder_.CreateICmpULE(lhs, rhs);
    case TokenKind::Gt:
        if (isFloat)
            return builder_.CreateFCmpOGT(lhs, rhs);
        if (isPtr)
            return builder_.CreateICmpUGT(lhs, rhs);
        return isSigned ? builder_.CreateICmpSGT(lhs, rhs) : builder_.CreateICmpUGT(lhs, rhs);
    case TokenKind::GtEq:
        if (isFloat)
            return builder_.CreateFCmpOGE(lhs, rhs);
        if (isPtr)
            return builder_.CreateICmpUGE(lhs, rhs);
        return isSigned ? builder_.CreateICmpSGE(lhs, rhs) : builder_.CreateICmpUGE(lhs, rhs);
    default:
        return nullptr;
    }
}

llvm::Value *CGModule::emitCastValue(llvm::Value *val, TypePtr fromTy, TypePtr toTy)
{
    if (!val || !fromTy || !toTy)
        return val;
    llvm::Type *dstLL = toLLVMType(toTy);
    if (val->getType() == dstLL)
        return val;

    bool fromInt = fromTy->isInt() || fromTy->isEnum() || fromTy->isBool();
    bool toInt = toTy->isInt() || toTy->isEnum();
    bool fromSigned =
        fromTy->isInt() ? fromTy->isSigned : (fromTy->isEnum() && fromTy->enumDecl->resolvedUnderlyingType->isSigned);
    bool toSigned =
        toTy->isInt() ? toTy->isSigned : (toTy->isEnum() && toTy->enumDecl->resolvedUnderlyingType->isSigned);
    bool fromPtr = fromTy->isPtr() || fromTy->isFnPtr();
    bool toPtr = toTy->isPtr() || toTy->isFnPtr();

    if (fromPtr && toPtr)
        return val; // opaque pointers!
    if (fromPtr && toInt)
        return builder_.CreatePtrToInt(val, dstLL, "ptr2int");
    if (fromInt && toPtr)
        return builder_.CreateIntToPtr(val, dstLL, "int2ptr");
    if (fromInt && toInt)
    {
        return builder_.CreateIntCast(val, dstLL, fromSigned, "intcast");
    }
    if (fromTy->isFloat() && toTy->isFloat())
    {
        return builder_.CreateFPCast(val, dstLL, "fpcast");
    }
    if (fromInt && toTy->isFloat())
    {
        return fromSigned ? builder_.CreateSIToFP(val, dstLL, "sitofp") : builder_.CreateUIToFP(val, dstLL, "uitofp");
    }
    if (fromTy->isFloat() && toInt)
    {
        return toSigned ? builder_.CreateFPToSI(val, dstLL, "fptosi") : builder_.CreateFPToUI(val, dstLL, "fptoui");
    }
    return val;
}

llvm::Value *CGModule::emitCast(const Expr *e)
{
    llvm::Value *v = emitExpr(e->lhs);
    return emitCastValue(v, e->lhs->resolvedType, e->resolvedType);
}

llvm::Value *CGModule::promoteVarArg(llvm::Value *val, TypePtr ty)
{
    if (!val || !ty)
        return val;
    if (ty->isBool())
        return builder_.CreateZExt(val, builder_.getInt32Ty(), "va.zext");
    if (ty->isInt() && ty->bitWidth < 32)
    {
        return ty->isSigned ? builder_.CreateSExt(val, builder_.getInt32Ty(), "va.sext")
                            : builder_.CreateZExt(val, builder_.getInt32Ty(), "va.zext");
    }
    if (ty->isEnum() && ty->enumDecl && ty->enumDecl->resolvedUnderlyingType)
    {
        TypePtr u = ty->enumDecl->resolvedUnderlyingType;
        if (u->isInt() && u->bitWidth < 32)
        {
            return u->isSigned ? builder_.CreateSExt(val, builder_.getInt32Ty(), "va.enum.sext")
                               : builder_.CreateZExt(val, builder_.getInt32Ty(), "va.enum.zext");
        }
    }
    if (ty->isFloat() && ty->bitWidth == 32)
    {
        return builder_.CreateFPExt(val, builder_.getDoubleTy(), "va.fpext");
    }
    return val;
}

llvm::Value *CGModule::emitCallCommon(llvm::Value *calleePtr, const std::vector<Expr *> &args,
                                      llvm::Value *extraSelfVal, TypePtr extraSelfTy, TypePtr fnPtrTy,
                                      bool isVariadicCall, uint32_t fixedCount)
{
    if (!calleePtr || !fnPtrTy || !fnPtrTy->isFnPtr())
        return nullptr;
    bool isCAbi = (fnPtrTy->abi == AbiKind::C);
    std::vector<ABIArgInfo> paramInfos;
    ABIArgInfo retInfo;
    // Registers left over after the fixed parameters; variadic arguments continue from here.
    SysVRegState regs;
    auto *llvmFnTy = createLLVMFunctionType(fnPtrTy->returnType, fnPtrTy->paramTypes, fnPtrTy->isVariadic, isCAbi,
                                            paramInfos, retInfo, &regs);

    std::vector<llvm::Value *> callArgs;
    std::vector<std::pair<unsigned, llvm::Attribute>> paramAttrs;
    llvm::AllocaInst *sretSlot = nullptr;

    if (retInfo.kind == ABIArgInfo::Kind::IndirectSRet)
    {
        sretSlot = createEntryAlloca(curFn_, retInfo.origType, std::max<uint64_t>(1, retInfo.align), "sret.tmp");
        paramAttrs.push_back(
            {static_cast<unsigned>(callArgs.size()), llvm::Attribute::getWithStructRetType(ctx_, retInfo.origType)});
        paramAttrs.push_back(
            {static_cast<unsigned>(callArgs.size()),
             llvm::Attribute::getWithAlignment(ctx_, llvm::Align(std::max<uint64_t>(1, retInfo.align)))});
        callArgs.push_back(sretSlot);
    }

    size_t pIdx = 0;
    auto pushArg = [&](llvm::Value *val, TypePtr ty, bool isVarArg) {
        ABIArgInfo varInfo;
        if (isVarArg)
        {
            // Variadic arguments follow the same C ABI classification as named ones.
            if (isCAbi)
                requireAggregateAbiSupport(ty);
            varInfo = abi_.classifyParam(ty, toLLVMType(ty), ctx_, isCAbi, isCAbi ? &regs : nullptr);
            if (!isCAbi || !ty->isAggregate())
            {
                callArgs.push_back(promoteVarArg(val, ty));
                return;
            }
        }
        const ABIArgInfo &pi = isVarArg ? varInfo : paramInfos[pIdx++];
        if (pi.kind == ABIArgInfo::Kind::Ignore)
            return;
        if (pi.kind == ABIArgInfo::Kind::IndirectByVal)
        {
            paramAttrs.push_back(
                {static_cast<unsigned>(callArgs.size()), llvm::Attribute::getWithByValType(ctx_, pi.origType)});
            paramAttrs.push_back(
                {static_cast<unsigned>(callArgs.size()),
                 llvm::Attribute::getWithAlignment(ctx_, llvm::Align(std::max<uint64_t>(1, pi.align)))});
            callArgs.push_back(coerceAggregateForCArg(val, ty, pi));
        }
        else if (pi.kind == ABIArgInfo::Kind::Coerce)
        {
            callArgs.push_back(coerceAggregateForCArg(val, ty, pi));
        }
        else
        {
            if (pi.ext == ABIArgInfo::ExtKind::ZExt)
            {
                paramAttrs.push_back(
                    {static_cast<unsigned>(callArgs.size()), llvm::Attribute::get(ctx_, llvm::Attribute::ZExt)});
            }
            else if (pi.ext == ABIArgInfo::ExtKind::SExt)
            {
                paramAttrs.push_back(
                    {static_cast<unsigned>(callArgs.size()), llvm::Attribute::get(ctx_, llvm::Attribute::SExt)});
            }
            callArgs.push_back(val);
        }
    };

    if (extraSelfVal)
    {
        pushArg(extraSelfVal, extraSelfTy, false);
    }
    for (size_t i = 0; i < args.size(); ++i)
    {
        llvm::Value *av = emitExpr(args[i]);
        if (blockTerminated())
            return nullptr;
        bool isVar = isVariadicCall && ((extraSelfVal ? i + 1 : i) >= fixedCount);
        pushArg(av, args[i]->resolvedType, isVar);
    }

    auto *call = builder_.CreateCall(llvmFnTy, calleePtr, callArgs);
    if (isCAbi)
        call->setCallingConv(llvm::CallingConv::C);
    if (retInfo.ext == ABIArgInfo::ExtKind::ZExt)
        call->addRetAttr(llvm::Attribute::ZExt);
    else if (retInfo.ext == ABIArgInfo::ExtKind::SExt)
        call->addRetAttr(llvm::Attribute::SExt);
    for (const auto &[idx, attr] : paramAttrs)
    {
        call->addParamAttr(idx, attr);
    }

    if (sretSlot)
    {
        return loadTyped(sretSlot, fnPtrTy->returnType, "sret.val");
    }
    if (retInfo.kind == ABIArgInfo::Kind::Coerce)
    {
        return uncoerceAggregateFromCArg(call, fnPtrTy->returnType, retInfo);
    }
    if (fnPtrTy->returnType->isUnit() || fnPtrTy->returnType->isVoid())
        return nullptr;
    return call;
}

llvm::Value *CGModule::emitCall(const Expr *e)
{
    llvm::Value *calleePtr = emitExpr(e->callee);
    TypePtr fnPtrTy = e->callee->resolvedType;
    if (e->callee->resolvedFnInst)
    {
        fnPtrTy = e->callee->resolvedFnInst->resolvedFnType;
    }
    else if (e->callee->resolvedMethodInst)
    {
        fnPtrTy = e->callee->resolvedMethodInst->resolvedFnType;
    }
    return emitCallCommon(calleePtr, e->args, nullptr, nullptr, fnPtrTy, e->resolvedIsVariadicCall,
                          e->resolvedFixedParamCount);
}

llvm::Value *CGModule::emitMember(const Expr *e)
{
    llvm::Value *ptr = emitLValue(e);
    if (!ptr)
        return nullptr;
    return loadTyped(ptr, e->resolvedType, e->memberName, e->resolvedAccessAlign);
}

llvm::Value *CGModule::emitMethodCall(const Expr *e)
{
    if (e->builtinMethod == BuiltinMethodKind::PtrOffset)
    {
        llvm::Value *basePtr = emitExpr(e->lhs);
        llvm::Value *offset = emitExpr(e->args[0]);
        llvm::Type *elemLL = toLLVMType(e->lhs->resolvedType->pointee);
        return builder_.CreateGEP(elemLL, basePtr, offset, "ptr_offset");
    }

    if (e->isFieldCall)
    {
        llvm::Value *basePtr = e->isArrow ? emitExpr(e->lhs) : emitLValue(e->lhs);
        if (!basePtr)
        {
            llvm::Value *tmpVal = emitExpr(e->lhs);
            if (!tmpVal)
                return nullptr;
            auto *slot = createEntryAlloca(curFn_, toLLVMType(e->resolvedAggregateType),
                                           std::max<uint64_t>(1, layout_.alignOf(e->resolvedAggregateType)),
                                           "agg.call.tmp");
            storeTyped(tmpVal, slot, e->resolvedAggregateType);
            basePtr = slot;
        }
        llvm::Value *fptr = fieldGEPPath(basePtr, e->resolvedAggregateType, e->resolvedIndex, e->resolvedIndexPath);
        llvm::Value *calleePtr = loadTyped(fptr, e->resolvedFieldFnType, e->memberName, e->resolvedAccessAlign);
        return emitCallCommon(calleePtr, e->args, nullptr, nullptr, e->resolvedFieldFnType,
                              e->resolvedIsVariadicCall, e->resolvedFixedParamCount);
    }

    const MethodDecl *m =
        e->resolvedMethodInst ? e->resolvedMethodInst : static_cast<const MethodDecl *>(e->resolvedDecl);
    if (!m)
        return nullptr;
    llvm::Function *fn = functions_[m->symbolName];
    if (!fn)
        return nullptr;

    llvm::Value *selfVal = nullptr;
    TypePtr selfTy = m->resolvedFnType->paramTypes[0];
    if (e->isArrow)
    {
        selfVal = emitExpr(e->lhs);
    }
    else
    {
        selfVal = emitExpr(e->lhs);
    }
    return emitCallCommon(fn, e->args, selfVal, selfTy, m->resolvedFnType, false, 0);
}

llvm::Value *CGModule::emitIndex(const Expr *e)
{
    llvm::Value *ptr = emitLValue(e);
    if (!ptr)
        return nullptr;
    return loadTyped(ptr, e->resolvedType, "elem", e->resolvedAccessAlign);
}

llvm::Value *CGModule::emitStructInit(const Expr *e)
{
    TypePtr aggTy = e->resolvedAggregateType;
    llvm::Type *llvmAgg = toLLVMType(aggTy);
    auto layOpt = layout_.computeRecordLayout(aggTy);
    uint64_t aggAlign = std::max<uint64_t>(1, layout_.alignOf(aggTy));
    auto *slot = createEntryAlloca(curFn_, llvmAgg, aggAlign, "struct.init");
    // Zero-initialize so padding bytes and inactive union bytes are deterministic
    storeTyped(llvm::Constant::getNullValue(llvmAgg), slot, aggTy, aggAlign);
    for (const auto &fi : e->fieldInits)
    {
        llvm::Value *val = emitExpr(fi.value);
        if (blockTerminated())
            return nullptr;
        llvm::Value *fptr = fieldGEPPath(slot, aggTy, fi.resolvedFieldIdx, fi.resolvedFieldPath);
        uint64_t falign = 0;
        if (fi.resolvedFieldPath.size() <= 1)
        {
            uint32_t idx = fi.resolvedFieldPath.empty() ? fi.resolvedFieldIdx : fi.resolvedFieldPath[0];
            if (layOpt && idx < layOpt->fieldAligns.size())
            {
                falign = std::max<uint64_t>(1, layOpt->fieldAligns[idx]);
            }
        }
        else
        {
            TypePtr curAgg = aggTy;
            for (size_t step = 0; step < fi.resolvedFieldPath.size(); ++step)
            {
                auto curLay = layout_.computeRecordLayout(curAgg);
                uint32_t idx = fi.resolvedFieldPath[step];
                if (!curLay || idx >= curLay->fieldAligns.size())
                    break;
                uint64_t stepAlign = std::max<uint64_t>(1, curLay->fieldAligns[idx]);
                falign = (falign == 0) ? stepAlign : std::min(falign, stepAlign);
                if (step + 1 < fi.resolvedFieldPath.size())
                {
                    const auto &fs = curAgg->isStruct() ? curAgg->structDecl->fields : curAgg->unionDecl->fields;
                    const auto &ps =
                        curAgg->isStruct() ? curAgg->structDecl->genericParams : curAgg->unionDecl->genericParams;
                    curAgg = layout_.substituteFieldType(fs[idx].resolvedType, ps, curAgg->genericArgs);
                }
            }
        }
        storeTyped(val, fptr, fi.value->resolvedType, falign);
    }
    return loadTyped(slot, aggTy, "", aggAlign);
}

llvm::Value *CGModule::emitArrayInit(const Expr *e)
{
    TypePtr arrTy = e->resolvedType;
    llvm::Type *llvmArr = toLLVMType(arrTy);
    auto *slot = createEntryAlloca(curFn_, llvmArr, layout_.alignOf(arrTy), "arr.init");
    for (size_t i = 0; i < e->elements.size(); ++i)
    {
        llvm::Value *val = emitExpr(e->elements[i]);
        if (blockTerminated())
            return nullptr;
        llvm::Value *eptr = builder_.CreateGEP(llvmArr, slot, {builder_.getInt64(0), builder_.getInt64(i)}, "arr.el");
        storeTyped(val, eptr, arrTy->elemType);
    }
    return loadTyped(slot, arrTy);
}

llvm::Value *CGModule::emitArrayRepeat(const Expr *e)
{
    TypePtr arrTy = e->resolvedType;
    llvm::Type *llvmArr = toLLVMType(arrTy);
    auto *slot = createEntryAlloca(curFn_, llvmArr, layout_.alignOf(arrTy), "arr.rep");
    llvm::Value *val = emitExpr(e->lhs);
    if (!val || blockTerminated())
        return nullptr;
    // Fast path for any zero-valued constant (ints, floats, null pointers, zero structs/arrays)
    if (auto *c = llvm::dyn_cast<llvm::Constant>(val); c && c->isNullValue())
    {
        storeTyped(llvm::Constant::getNullValue(llvmArr), slot, arrTy);
        return loadTyped(slot, arrTy);
    }
    if (arrTy->arrayLen > 16)
    {
        // Emit a compact IR loop instead of unrolling large array repeats
        auto *idxSlot = createEntryAlloca(curFn_, builder_.getInt64Ty(), 8, "arr.rep.idx");
        builder_.CreateStore(builder_.getInt64(0), idxSlot);
        auto *condBB = llvm::BasicBlock::Create(ctx_, "arr.rep.cond", curFn_);
        auto *bodyBB = llvm::BasicBlock::Create(ctx_, "arr.rep.body", curFn_);
        auto *endBB = llvm::BasicBlock::Create(ctx_, "arr.rep.end", curFn_);
        builder_.CreateBr(condBB);
        builder_.SetInsertPoint(condBB);
        llvm::Value *curIdx = builder_.CreateLoad(builder_.getInt64Ty(), idxSlot, "i");
        llvm::Value *cond = builder_.CreateICmpULT(curIdx, builder_.getInt64(arrTy->arrayLen));
        builder_.CreateCondBr(cond, bodyBB, endBB);
        builder_.SetInsertPoint(bodyBB);
        llvm::Value *eptr = builder_.CreateGEP(llvmArr, slot, {builder_.getInt64(0), curIdx}, "arr.el");
        storeTyped(val, eptr, arrTy->elemType);
        builder_.CreateStore(builder_.CreateAdd(curIdx, builder_.getInt64(1)), idxSlot);
        builder_.CreateBr(condBB);
        builder_.SetInsertPoint(endBB);
        return loadTyped(slot, arrTy);
    }
    for (uint64_t i = 0; i < arrTy->arrayLen; ++i)
    {
        llvm::Value *eptr = builder_.CreateGEP(llvmArr, slot, {builder_.getInt64(0), builder_.getInt64(i)}, "arr.el");
        storeTyped(val, eptr, arrTy->elemType);
    }
    return loadTyped(slot, arrTy);
}

llvm::Value *CGModule::emitIf(const Expr *e)
{
    llvm::Value *cond = emitExpr(e->cond);
    if (!cond || blockTerminated())
        return nullptr;

    bool hasValue = e->resolvedType && !e->resolvedType->isUnit() && !e->resolvedType->isVoid();
    llvm::AllocaInst *resSlot = nullptr;
    if (hasValue)
    {
        resSlot = createEntryAlloca(curFn_, toLLVMType(e->resolvedType), layout_.alignOf(e->resolvedType), "if.res");
    }

    auto *thenBB = llvm::BasicBlock::Create(ctx_, "if.then", curFn_);
    auto *elseBB = e->elseBranch ? llvm::BasicBlock::Create(ctx_, "if.else", curFn_) : nullptr;
    auto *mergeBB = llvm::BasicBlock::Create(ctx_, "if.end", curFn_);

    builder_.CreateCondBr(cond, thenBB, elseBB ? elseBB : mergeBB);

    builder_.SetInsertPoint(thenBB);
    llvm::Value *tv = emitExpr(e->thenBranch);
    if (!blockTerminated())
    {
        if (resSlot && tv)
            storeTyped(tv, resSlot, e->resolvedType);
        builder_.CreateBr(mergeBB);
    }

    if (elseBB)
    {
        builder_.SetInsertPoint(elseBB);
        llvm::Value *ev = emitExpr(e->elseBranch);
        if (!blockTerminated())
        {
            if (resSlot && ev)
                storeTyped(ev, resSlot, e->resolvedType);
            builder_.CreateBr(mergeBB);
        }
    }

    builder_.SetInsertPoint(mergeBB);
    return resSlot ? loadTyped(resSlot, e->resolvedType, "if.val") : nullptr;
}

llvm::Value *CGModule::emitWhile(const Expr *e)
{
    auto *condBB = llvm::BasicBlock::Create(ctx_, "while.cond", curFn_);
    auto *bodyBB = llvm::BasicBlock::Create(ctx_, "while.body", curFn_);
    auto *endBB = llvm::BasicBlock::Create(ctx_, "while.end", curFn_);

    builder_.CreateBr(condBB);
    builder_.SetInsertPoint(condBB);
    llvm::Value *cond = emitExpr(e->cond);
    if (!cond || blockTerminated())
        return nullptr;
    builder_.CreateCondBr(cond, bodyBB, endBB);

    loopStack_.push_back({endBB, condBB, nullptr, nullptr});
    builder_.SetInsertPoint(bodyBB);
    emitExpr(e->thenBranch);
    if (!blockTerminated())
        builder_.CreateBr(condBB);
    loopStack_.pop_back();

    builder_.SetInsertPoint(endBB);
    return nullptr;
}

llvm::Value *CGModule::emitLoop(const Expr *e)
{
    auto *bodyBB = llvm::BasicBlock::Create(ctx_, "loop.body", curFn_);
    auto *endBB = llvm::BasicBlock::Create(ctx_, "loop.end", curFn_);

    bool hasValue = e->resolvedType && !e->resolvedType->isUnit() && !e->resolvedType->isVoid();
    llvm::AllocaInst *breakSlot = nullptr;
    if (hasValue)
    {
        breakSlot =
            createEntryAlloca(curFn_, toLLVMType(e->resolvedType), layout_.alignOf(e->resolvedType), "loop.res");
    }

    builder_.CreateBr(bodyBB);
    loopStack_.push_back({endBB, bodyBB, breakSlot, e->resolvedType});
    builder_.SetInsertPoint(bodyBB);
    emitExpr(e->thenBranch);
    if (!blockTerminated())
        builder_.CreateBr(bodyBB);
    loopStack_.pop_back();

    builder_.SetInsertPoint(endBB);
    return breakSlot ? loadTyped(breakSlot, e->resolvedType, "loop.val") : nullptr;
}

llvm::Value *CGModule::emitPatternCond(llvm::Value *scrutVal, TypePtr scrutTy, const Pattern *pat)
{
    if (!pat)
        return builder_.getInt1(false);
    llvm::Type *sty = scrutVal->getType();
    bool isSigned = scrutTy->isSigned || (scrutTy->isEnum() && scrutTy->enumDecl->resolvedUnderlyingType->isSigned);

    switch (pat->kind)
    {
    case PatternKind::Wildcard:
        return builder_.getInt1(true);
    case PatternKind::Bool:
        return builder_.CreateICmpEQ(scrutVal, builder_.getInt1(pat->boolVal));
    case PatternKind::Int:
    case PatternKind::Byte: {
        auto *c = llvm::ConstantInt::get(sty, static_cast<uint64_t>(pat->intStart), isSigned);
        return builder_.CreateICmpEQ(scrutVal, c);
    }
    case PatternKind::EnumPath: {
        auto *c = llvm::ConstantInt::get(sty, static_cast<uint64_t>(pat->resolvedDiscriminant), isSigned);
        return builder_.CreateICmpEQ(scrutVal, c);
    }
    case PatternKind::IntRange:
    case PatternKind::ByteRange: {
        auto *lo = llvm::ConstantInt::get(sty, static_cast<uint64_t>(pat->intStart), isSigned);
        auto *hi = llvm::ConstantInt::get(sty, static_cast<uint64_t>(pat->intEnd), isSigned);
        llvm::Value *ge = isSigned ? builder_.CreateICmpSGE(scrutVal, lo) : builder_.CreateICmpUGE(scrutVal, lo);
        llvm::Value *le =
            pat->isInclusive ? (isSigned ? builder_.CreateICmpSLE(scrutVal, hi) : builder_.CreateICmpULE(scrutVal, hi))
                             : (isSigned ? builder_.CreateICmpSLT(scrutVal, hi) : builder_.CreateICmpULT(scrutVal, hi));
        return builder_.CreateAnd(ge, le);
    }
    case PatternKind::Or: {
        llvm::Value *acc = builder_.getInt1(false);
        for (const Pattern *alt : pat->alternatives)
        {
            acc = builder_.CreateOr(acc, emitPatternCond(scrutVal, scrutTy, alt));
        }
        return acc;
    }
    }
    return builder_.getInt1(false);
}

llvm::Value *CGModule::emitMatch(const Expr *e)
{
    llvm::Value *scrut = emitExpr(e->scrutinee);
    if (!scrut || blockTerminated())
        return nullptr;
    TypePtr scrutTy = e->scrutinee->resolvedType;

    bool hasValue = e->resolvedType && !e->resolvedType->isUnit() && !e->resolvedType->isVoid();
    llvm::AllocaInst *resSlot = nullptr;
    if (hasValue)
    {
        resSlot = createEntryAlloca(curFn_, toLLVMType(e->resolvedType), layout_.alignOf(e->resolvedType), "match.res");
    }

    auto *endBB = llvm::BasicBlock::Create(ctx_, "match.end", curFn_);

    // Fast path: lower pure discrete integer/bool/enum literal matches to an LLVM switch instruction
    auto isSwitchPat = [](const Pattern *p, auto &&self) -> bool {
        if (!p)
            return false;
        switch (p->kind)
        {
        case PatternKind::Bool:
        case PatternKind::Int:
        case PatternKind::Byte:
        case PatternKind::EnumPath:
            return true;
        case PatternKind::Or:
            for (const Pattern *alt : p->alternatives)
            {
                if (!self(alt, self))
                    return false;
            }
            return !p->alternatives.empty();
        default:
            return false;
        }
    };

    bool canUseSwitch = scrut->getType()->isIntegerTy() && !e->arms.empty();
    size_t wildcardIdx = e->arms.size();
    for (size_t i = 0; i < e->arms.size() && canUseSwitch; ++i)
    {
        if (e->arms[i].pattern && e->arms[i].pattern->kind == PatternKind::Wildcard)
        {
            wildcardIdx = i;
            break;
        }
        if (!isSwitchPat(e->arms[i].pattern, isSwitchPat))
        {
            canUseSwitch = false;
        }
    }

    if (canUseSwitch)
    {
        auto *intTy = llvm::cast<llvm::IntegerType>(scrut->getType());
        bool isSigned = scrutTy->isSigned || (scrutTy->isEnum() && scrutTy->enumDecl->resolvedUnderlyingType->isSigned);
        llvm::BasicBlock *defaultBB =
            (wildcardIdx < e->arms.size()) ? llvm::BasicBlock::Create(ctx_, "match.default", curFn_) : endBB;
        auto *sw = builder_.CreateSwitch(scrut, defaultBB, static_cast<unsigned>(e->arms.size()));

        std::unordered_set<std::string> seenCases;
        auto addCases = [&](const Pattern *p, llvm::BasicBlock *targetBB, auto &&self) -> void {
            if (!p)
                return;
            if (p->kind == PatternKind::Or)
            {
                for (const Pattern *alt : p->alternatives)
                    self(alt, targetBB, self);
                return;
            }
            llvm::ConstantInt *ci = nullptr;
            if (p->kind == PatternKind::Bool)
            {
                ci = llvm::ConstantInt::get(intTy, p->boolVal ? 1 : 0, false);
            }
            else if (p->kind == PatternKind::Int || p->kind == PatternKind::Byte)
            {
                KrustU128 bits = static_cast<KrustU128>(p->intStart);
                llvm::APInt ap(intTy->getBitWidth(), llvm::ArrayRef<uint64_t>{static_cast<uint64_t>(bits),
                                                                              static_cast<uint64_t>(bits >> 64)});
                ci = llvm::ConstantInt::get(ctx_, ap);
            }
            else if (p->kind == PatternKind::EnumPath)
            {
                ci = llvm::ConstantInt::get(intTy, static_cast<uint64_t>(p->resolvedDiscriminant), isSigned);
            }
            if (!ci)
                return;
            llvm::SmallString<40> key;
            ci->getValue().toStringUnsigned(key, 16);
            if (seenCases.insert(std::string(key.str())).second)
            {
                sw->addCase(ci, targetBB);
            }
        };

        for (size_t i = 0; i < wildcardIdx; ++i)
        {
            auto *armBB = llvm::BasicBlock::Create(ctx_, "match.arm", curFn_);
            addCases(e->arms[i].pattern, armBB, addCases);
            builder_.SetInsertPoint(armBB);
            llvm::Value *val = emitExpr(e->arms[i].body);
            if (!blockTerminated())
            {
                if (resSlot && val)
                    storeTyped(val, resSlot, e->resolvedType);
                builder_.CreateBr(endBB);
            }
        }
        if (wildcardIdx < e->arms.size())
        {
            builder_.SetInsertPoint(defaultBB);
            llvm::Value *val = emitExpr(e->arms[wildcardIdx].body);
            if (!blockTerminated())
            {
                if (resSlot && val)
                    storeTyped(val, resSlot, e->resolvedType);
                builder_.CreateBr(endBB);
            }
        }
        builder_.SetInsertPoint(endBB);
        return resSlot ? loadTyped(resSlot, e->resolvedType, "match.val") : nullptr;
    }

    for (size_t i = 0; i < e->arms.size(); ++i)
    {
        if (e->arms[i].pattern && e->arms[i].pattern->kind == PatternKind::Wildcard)
        {
            auto *armBB = llvm::BasicBlock::Create(ctx_, "match.arm", curFn_);
            builder_.CreateBr(armBB);
            builder_.SetInsertPoint(armBB);
            llvm::Value *val = emitExpr(e->arms[i].body);
            if (!blockTerminated())
            {
                if (resSlot && val)
                    storeTyped(val, resSlot, e->resolvedType);
                builder_.CreateBr(endBB);
            }
            builder_.SetInsertPoint(endBB);
            return resSlot ? loadTyped(resSlot, e->resolvedType, "match.val") : nullptr;
        }
        auto *armBB = llvm::BasicBlock::Create(ctx_, "match.arm", curFn_);
        auto *nextBB = llvm::BasicBlock::Create(ctx_, "match.next", curFn_);
        llvm::Value *cond = emitPatternCond(scrut, scrutTy, e->arms[i].pattern);
        builder_.CreateCondBr(cond, armBB, nextBB);

        builder_.SetInsertPoint(armBB);
        llvm::Value *val = emitExpr(e->arms[i].body);
        if (!blockTerminated())
        {
            if (resSlot && val)
                storeTyped(val, resSlot, e->resolvedType);
            builder_.CreateBr(endBB);
        }
        builder_.SetInsertPoint(nextBB);
    }
    builder_.CreateBr(endBB);
    builder_.SetInsertPoint(endBB);
    return resSlot ? loadTyped(resSlot, e->resolvedType, "match.val") : nullptr;
}

} // namespace krust
