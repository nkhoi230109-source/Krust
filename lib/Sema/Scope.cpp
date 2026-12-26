#include "krust/Sema/Scope.h"

namespace krust
{

bool Scope::insertValue(const ValueSymbol &sym)
{
    auto [it, inserted] = values_.try_emplace(sym.name, sym);
    return inserted;
}

void Scope::setValue(const ValueSymbol &sym)
{
    values_.insert_or_assign(sym.name, sym);
}

ValueSymbol *Scope::lookupValue(const std::string &name)
{
    if (auto it = values_.find(name); it != values_.end())
        return &it->second;
    return parent_ ? parent_->lookupValue(name) : nullptr;
}

ValueSymbol *Scope::lookupValueLocal(const std::string &name)
{
    if (auto it = values_.find(name); it != values_.end())
        return &it->second;
    return nullptr;
}

bool Scope::insertType(const TypeSymbol &sym)
{
    auto [it, inserted] = types_.try_emplace(sym.name, sym);
    return inserted;
}

TypeSymbol *Scope::lookupType(const std::string &name)
{
    if (auto it = types_.find(name); it != types_.end())
        return &it->second;
    return parent_ ? parent_->lookupType(name) : nullptr;
}

TypeSymbol *Scope::lookupTypeLocal(const std::string &name)
{
    if (auto it = types_.find(name); it != types_.end())
        return &it->second;
    return nullptr;
}

ScopeStack::ScopeStack()
{
    scopes_.push_back(std::make_unique<Scope>(nullptr));
}

void ScopeStack::push()
{
    Scope *parent = scopes_.empty() ? nullptr : scopes_.back().get();
    scopes_.push_back(std::make_unique<Scope>(parent));
}

void ScopeStack::pop()
{
    if (scopes_.size() > 1)
    {
        scopes_.pop_back();
    }
}

} // namespace krust
