#include "krust/Sema/Monomorphizer.h"

namespace krust {

void Monomorphizer::recordAggregate(TypePtr aggTy) {
    if (!aggTy || !aggTy->isAggregate() || aggTy->genericArgs.empty()) return;
    if (aggTy->containsGenericOrUnresolved() || aggTy->containsTypeVar()) return;
    std::string key = aggTy->mangledName;
    if (aggSet_.insert(key).second) {
        aggregates_.push_back(aggTy);
    }
}

FnDecl *Monomorphizer::lookupFnInst(const std::string &symbol) const {
    auto it = fnMap_.find(symbol);
    return it == fnMap_.end() ? nullptr : it->second;
}

void Monomorphizer::enqueueFnInst(const PendingFnInst &item) {
    if (fnMap_.count(item.symbolName)) return;
    fnMap_[item.symbolName] = item.instDecl;
    allFns_.push_back(item.instDecl);
    fnQueue_.push_back(item);
}

bool Monomorphizer::popFnInst(PendingFnInst &out) {
    if (fnQueue_.empty()) return false;
    out = fnQueue_.back();
    fnQueue_.pop_back();
    return true;
}

MethodDecl *Monomorphizer::lookupMethodInst(const std::string &symbol) const {
    auto it = methodMap_.find(symbol);
    return it == methodMap_.end() ? nullptr : it->second;
}

void Monomorphizer::enqueueMethodInst(const PendingMethodInst &item) {
    if (methodMap_.count(item.symbolName)) return;
    methodMap_[item.symbolName] = item.instDecl;
    allMethods_.push_back(item.instDecl);
    methodQueue_.push_back(item);
}

bool Monomorphizer::popMethodInst(PendingMethodInst &out) {
    if (methodQueue_.empty()) return false;
    out = methodQueue_.back();
    methodQueue_.pop_back();
    return true;
}

std::string Monomorphizer::mangleFn(const FnDecl *fn, const std::vector<GenericArgVal> &args) {
    return TypeContext::mangleGenericInstance(fn->name, args);
}

std::string Monomorphizer::mangleMethod(const StructDecl *sd,
                                        const std::vector<GenericArgVal> &ownerArgs,
                                        const MethodDecl *m,
                                        const std::vector<GenericArgVal> &methodArgs) {
    std::string base = "_K_" + sd->name;
    if (!ownerArgs.empty()) {
        base = TypeContext::mangleGenericInstance(sd->name, ownerArgs);
    }
    if (methodArgs.empty()) {
        return base + "__" + m->name;
    }
    return base + "__" + TypeContext::mangleGenericInstance(m->name, methodArgs);
}

} // namespace krust
