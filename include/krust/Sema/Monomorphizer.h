#pragma once

#include "krust/AST/AST.h"
#include "krust/AST/Type.h"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace krust {

struct PendingFnInst {
    const FnDecl *templateDecl = nullptr;
    FnDecl *instDecl = nullptr;
    std::vector<GenericArgVal> args;
    std::string symbolName;
};

struct PendingMethodInst {
    const MethodDecl *templateDecl = nullptr;
    MethodDecl *instDecl = nullptr;
    TypePtr ownerSelfType = nullptr;
    std::vector<GenericArgVal> ownerArgs;
    std::vector<GenericArgVal> methodArgs;
    std::string symbolName;
};

class Monomorphizer {
public:
    static constexpr uint32_t kMaxGenericDepth = 64;

    void recordAggregate(TypePtr aggTy);
    const std::vector<TypePtr> &aggregates() const { return aggregates_; }

    bool hasFnInst(const std::string &symbol) const { return fnMap_.count(symbol) != 0; }
    FnDecl *lookupFnInst(const std::string &symbol) const;
    void enqueueFnInst(const PendingFnInst &item);
    bool popFnInst(PendingFnInst &out);
    const std::vector<FnDecl *> &allFnInsts() const { return allFns_; }

    bool hasMethodInst(const std::string &symbol) const { return methodMap_.count(symbol) != 0; }
    MethodDecl *lookupMethodInst(const std::string &symbol) const;
    void enqueueMethodInst(const PendingMethodInst &item);
    bool popMethodInst(PendingMethodInst &out);
    const std::vector<MethodDecl *> &allMethodInsts() const { return allMethods_; }

    static std::string mangleFn(const FnDecl *fn, const std::vector<GenericArgVal> &args);
    static std::string mangleMethod(const StructDecl *sd,
                                    const std::vector<GenericArgVal> &ownerArgs,
                                    const MethodDecl *m,
                                    const std::vector<GenericArgVal> &methodArgs);

private:
    std::unordered_set<std::string> aggSet_;
    std::vector<TypePtr> aggregates_;

    std::unordered_map<std::string, FnDecl *> fnMap_;
    std::vector<FnDecl *> allFns_;
    std::vector<PendingFnInst> fnQueue_;

    std::unordered_map<std::string, MethodDecl *> methodMap_;
    std::vector<MethodDecl *> allMethods_;
    std::vector<PendingMethodInst> methodQueue_;
};

} // namespace krust
