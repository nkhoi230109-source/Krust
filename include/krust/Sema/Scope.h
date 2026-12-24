#pragma once

#include "krust/AST/AST.h"
#include "krust/AST/Type.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace krust {

struct ValueSymbol {
    BindingKind kind = BindingKind::None;
    std::string name;
    TypePtr type = nullptr;
    const void *decl = nullptr;
    KrustU128 constGenericVal = 0;
    Stmt *letStmt = nullptr; // for unused warning tracking
    bool isImported = false;
};

enum class TypeSymbolKind {
    Struct,
    Union,
    Enum,
    TypeAlias,
    GenericParam,
    SelfType,
};

struct TypeSymbol {
    TypeSymbolKind kind = TypeSymbolKind::Struct;
    std::string name;
    const void *decl = nullptr;
    TypePtr resolvedType = nullptr;
    uint32_t genericIndex = 0;
};

class Scope {
public:
    explicit Scope(Scope *parent = nullptr) : parent_(parent) {}

    Scope *parent() const { return parent_; }

    bool insertValue(const ValueSymbol &sym);
    void setValue(const ValueSymbol &sym);
    ValueSymbol *lookupValue(const std::string &name);
    ValueSymbol *lookupValueLocal(const std::string &name);

    bool insertType(const TypeSymbol &sym);
    TypeSymbol *lookupType(const std::string &name);
    TypeSymbol *lookupTypeLocal(const std::string &name);

private:
    Scope *parent_ = nullptr;
    std::unordered_map<std::string, ValueSymbol> values_;
    std::unordered_map<std::string, TypeSymbol> types_;
};

class ScopeStack {
public:
    ScopeStack();

    void push();
    void pop();
    Scope *current() { return scopes_.back().get(); }

    bool insertValue(const ValueSymbol &sym) { return scopes_.back()->insertValue(sym); }
    void setValue(const ValueSymbol &sym) { scopes_.back()->setValue(sym); }
    ValueSymbol *lookupValue(const std::string &name) { return scopes_.back()->lookupValue(name); }
    ValueSymbol *lookupValueLocal(const std::string &name) { return scopes_.back()->lookupValueLocal(name); }

    bool insertType(const TypeSymbol &sym) { return scopes_.back()->insertType(sym); }
    TypeSymbol *lookupType(const std::string &name) { return scopes_.back()->lookupType(name); }
    TypeSymbol *lookupTypeLocal(const std::string &name) { return scopes_.back()->lookupTypeLocal(name); }

private:
    std::vector<std::unique_ptr<Scope>> scopes_;
};

} // namespace krust
