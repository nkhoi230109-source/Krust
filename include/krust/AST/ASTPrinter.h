#pragma once

#include "krust/AST/AST.h"

#include <ostream>

namespace krust {

class ASTPrinter {
public:
    explicit ASTPrinter(std::ostream &os, bool showTypes = false);

    void print(const TranslationUnit &tu);
    void printDecl(const Decl *d, int indent = 0);
    void printStmt(const Stmt *s, int indent = 0);
    void printExpr(const Expr *e, int indent = 0);
    void printTypeExpr(const TypeExpr *t);

private:
    void pad(int indent);
    void printAttrs(const std::vector<Attribute> &attrs, int indent);

    std::ostream &os_;
    bool showTypes_;
};

} // namespace krust
