#pragma once

#include "krust/AST/AST.h"
#include "krust/AST/Type.h"

#include <memory>
#include <vector>

namespace krust {

class ASTContext {
public:
    explicit ASTContext(const TargetInfo &target) : types_(target) {}

    TypeContext &types() { return types_; }
    const TypeContext &types() const { return types_; }
    const TargetInfo &target() const { return types_.target(); }

    // Deep-clone helpers used cleanly by Monomorphizer
    Expr *cloneExpr(const Expr *e);
    Stmt *cloneStmt(const Stmt *s);
    TypeExpr *cloneTypeExpr(const TypeExpr *t);
    Pattern *clonePattern(const Pattern *p);

    template <typename T, typename... Args>
    T *create(Args &&...args) {
        return arena_.create<T>(std::forward<Args>(args)...);
    }

private:
    struct NodeHolderBase {
        virtual ~NodeHolderBase() = default;
    };
    template <typename T>
    struct NodeHolder final : NodeHolderBase {
        std::unique_ptr<T> ptr;
        explicit NodeHolder(std::unique_ptr<T> p) : ptr(std::move(p)) {}
    };

    class Arena {
    public:
        template <typename T, typename... Args>
        T *create(Args &&...args) {
            auto holder = std::make_unique<NodeHolder<T>>(std::make_unique<T>(std::forward<Args>(args)...));
            T *raw = holder->ptr.get();
            items_.push_back(std::move(holder));
            return raw;
        }
    private:
        std::vector<std::unique_ptr<NodeHolderBase>> items_;
    };

    TypeContext types_;
    Arena arena_;
};

} // namespace krust
