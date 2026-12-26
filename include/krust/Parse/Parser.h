#pragma once

#include "krust/AST/AST.h"
#include "krust/AST/ASTContext.h"
#include "krust/Basic/Diagnostic.h"
#include "krust/Lex/Token.h"

#include <vector>

namespace krust {

class Parser {
public:
    Parser(std::vector<Token> tokens, FileID fileID, ASTContext &ctx, DiagnosticsEngine &diags);

    TranslationUnit *parseTranslationUnit();

private:
    // Token cursor helpers
    const Token &cur() const;
    const Token &peek(size_t ahead = 1) const;
    const Token &advance();
    bool atEnd() const;
    bool check(TokenKind k) const { return cur().kind == k; }
    bool match(TokenKind k);
    bool expect(TokenKind k, const char *what = nullptr);
    bool consumeClosingAngle(); // handles splitting '>>' into '>' '>' for nested generics

    // Recursion guard: every later pass walks the tree recursively, so its depth has to be bounded.
    static constexpr unsigned kMaxNesting = 10000;
    static constexpr unsigned kMaxOperatorChain = 100000;
    unsigned nesting_ = 0;
    bool tooDeep_ = false;
    struct NestingGuard {
        explicit NestingGuard(Parser &p) : parser(p) { ++parser.nesting_; }
        ~NestingGuard() { --parser.nesting_; }
        Parser &parser;
    };
    void reportTooDeep();
    Expr *tooDeepExpr();

    // Error recovery
    void synchronizeItem();
    void synchronizeStmt();

    // Attributes
    std::vector<Attribute> parseAttributes();
    Attribute parseOneAttribute();

    // Items / Declarations
    Decl *parseItem();
    ImportDecl *parseImportDecl(std::vector<Attribute> attrs);
    StructDecl *parseStructDecl(std::vector<Attribute> attrs);
    UnionDecl *parseUnionDecl(std::vector<Attribute> attrs);
    void parseRecordFields(std::vector<FieldDecl> &outFields, const char *errMsg);
    EnumDecl *parseEnumDecl(std::vector<Attribute> attrs);
    TypeAliasDecl *parseTypeAliasDecl(std::vector<Attribute> attrs);
    ConstDecl *parseConstDecl(std::vector<Attribute> attrs);
    StaticDecl *parseStaticDecl(std::vector<Attribute> attrs, bool isExtern, AbiKind abi);
    FnDecl *parseFnDecl(std::vector<Attribute> attrs, AbiKind abi, bool isExternDecl);
    ImplBlock *parseImplBlock(std::vector<Attribute> attrs);
    MethodDecl *parseMethodDecl(std::vector<Attribute> attrs);
    ExternBlock *parseExternBlock(std::vector<Attribute> attrs);
    AbiKind parseAbiSpec();

    // Generics
    std::vector<GenericParam> parseGenericParams();
    std::vector<GenericArg> parseGenericArgs(bool inTurbofish);
    std::vector<GenericArg> parseTurbofish();

    // Types
    TypeExpr *parseType();
    bool startsType(const Token &t) const;

    // Statements
    Stmt *parseStmt();
    Stmt *parseLetStmt();
    Expr *parseBlockExpr();

    // Expressions (Pratt parser)
    Expr *parseExpr(bool allowStructInit = true);
    Expr *parseAssignExpr(bool allowStructInit);
    Expr *parseBinaryExpr(int minPrec, bool allowStructInit);
    Expr *parseCastExpr(bool allowStructInit);
    Expr *parseUnaryExpr(bool allowStructInit);
    Expr *parsePostfixExpr(bool allowStructInit);
    Expr *parsePrimaryExpr(bool allowStructInit);
    Expr *parsePathOrStructExpr(bool allowStructInit);
    Expr *parseIfExpr();
    Expr *parseWhileExpr();
    Expr *parseLoopExpr();
    Expr *parseMatchExpr();
    Expr *parseArrayExpr();
    Expr *parseSizeOrAlignOf(ExprKind kind);
    Expr *parseOffsetOf();
    Expr *parseVaIntrinsic(ExprKind kind);

    // Patterns
    Pattern *parsePattern();
    Pattern *parseSinglePattern();

    static int binaryPrecedence(TokenKind op);
    static bool isBlockLikeExpr(const Expr *e);
    std::vector<Expr *> parseCallArgs();

    std::vector<Token> tokens_;
    size_t pos_ = 0;
    FileID fileID_;
    ASTContext &ctx_;
    DiagnosticsEngine &diags_;
    uint32_t anonCounter_ = 0;
};

} // namespace krust
