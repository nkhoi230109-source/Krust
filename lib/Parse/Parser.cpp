#include "krust/Parse/Parser.h"

namespace krust
{

Parser::Parser(std::vector<Token> tokens, FileID fileID, ASTContext &ctx, DiagnosticsEngine &diags)
    : tokens_(std::move(tokens)), fileID_(fileID), ctx_(ctx), diags_(diags)
{
    if (tokens_.empty() || tokens_.back().kind != TokenKind::Eof)
    {
        Token eof;
        eof.kind = TokenKind::Eof;
        tokens_.push_back(eof);
    }
}

const Token &Parser::cur() const
{
    return pos_ < tokens_.size() ? tokens_[pos_] : tokens_.back();
}

const Token &Parser::peek(size_t ahead) const
{
    size_t idx = pos_ + ahead;
    return idx < tokens_.size() ? tokens_[idx] : tokens_.back();
}

const Token &Parser::advance()
{
    if (pos_ < tokens_.size() - 1)
        return tokens_[pos_++];
    return tokens_.back();
}

bool Parser::atEnd() const
{
    return cur().kind == TokenKind::Eof;
}

bool Parser::match(TokenKind k)
{
    if (check(k))
    {
        advance();
        return true;
    }
    return false;
}

bool Parser::expect(TokenKind k, const char *what)
{
    if (check(k))
    {
        advance();
        return true;
    }
    if (tooDeep_)
        return false; // unwinding after the depth limit; further errors are noise
    std::string msg = "expected ";
    if (what)
        msg += what;
    else
        msg += "'" + std::string(tokenKindName(k)) + "'";
    msg += ", found '" + std::string(cur().spelling.empty() ? tokenKindName(cur().kind) : cur().spelling) + "'";
    diags_.error(DiagID::ExpectedToken, cur().range, std::move(msg));
    return false;
}

bool Parser::consumeClosingAngle()
{
    if (check(TokenKind::Gt))
    {
        advance();
        return true;
    }
    if (check(TokenKind::Shr))
    {
        // Split '>>' into '>' and '>' in-place
        Token &t = tokens_[pos_];
        t.kind = TokenKind::Gt;
        t.range.begin.offset += 1;
        t.spelling = ">";
        return true;
    }
    if (check(TokenKind::GtEq))
    {
        Token &t = tokens_[pos_];
        t.kind = TokenKind::Eq;
        t.range.begin.offset += 1;
        t.spelling = "=";
        return true;
    }
    if (check(TokenKind::ShrEq))
    {
        Token &t = tokens_[pos_];
        t.kind = TokenKind::GtEq;
        t.range.begin.offset += 1;
        t.spelling = ">=";
        return true;
    }
    expect(TokenKind::Gt, "'>'");
    return false;
}

void Parser::synchronizeItem()
{
    while (!atEnd())
    {
        switch (cur().kind)
        {
        case TokenKind::HashLBrack:
        case TokenKind::KwImport:
        case TokenKind::KwStruct:
        case TokenKind::KwUnion:
        case TokenKind::KwEnum:
        case TokenKind::KwType:
        case TokenKind::KwConst:
        case TokenKind::KwStatic:
        case TokenKind::KwImpl:
        case TokenKind::KwExtern:
        case TokenKind::KwFn:
            return;
        case TokenKind::RBrace:
        case TokenKind::Semi:
            advance();
            return;
        default:
            advance();
            break;
        }
    }
}

void Parser::synchronizeStmt()
{
    while (!atEnd())
    {
        if (cur().kind == TokenKind::Semi)
        {
            advance();
            return;
        }
        switch (cur().kind)
        {
        case TokenKind::RBrace:
        case TokenKind::KwLet:
        case TokenKind::KwReturn:
        case TokenKind::KwBreak:
        case TokenKind::KwContinue:
        case TokenKind::KwIf:
        case TokenKind::KwWhile:
        case TokenKind::KwLoop:
        case TokenKind::KwMatch:
        case TokenKind::KwConst:
            return;
        default:
            advance();
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// Attributes
// ---------------------------------------------------------------------------

Attribute Parser::parseOneAttribute()
{
    Attribute attr;
    attr.range.begin = cur().range.begin;
    expect(TokenKind::HashLBrack, "'#['");
    if (!check(TokenKind::Ident))
    {
        diags_.error(DiagID::InvalidAttribute, cur().range, "expected attribute name");
    }
    else
    {
        attr.name = std::string(advance().spelling);
    }

    if (match(TokenKind::Eq))
    {
        attr.hasEqValue = true;
        if (check(TokenKind::StringLit))
        {
            attr.eqIsString = true;
            attr.eqStrVal = advance().decodedString;
        }
        else if (check(TokenKind::IntLit))
        {
            attr.eqIntVal = advance().intValue;
        }
        else if (check(TokenKind::Ident))
        {
            attr.eqIsString = true;
            attr.eqStrVal = std::string(advance().spelling);
        }
        else
        {
            diags_.error(DiagID::InvalidAttribute, cur().range, "expected attribute value after '='");
        }
    }
    else if (match(TokenKind::LParen))
    {
        while (!check(TokenKind::RParen) && !atEnd())
        {
            AttrArg arg;
            if (check(TokenKind::StringLit))
            {
                arg.isString = true;
                arg.strVal = advance().decodedString;
            }
            else if (check(TokenKind::IntLit))
            {
                arg.isInt = true;
                arg.intVal = advance().intValue;
            }
            else if (check(TokenKind::Ident))
            {
                arg.ident = std::string(advance().spelling);
                if (match(TokenKind::LParen))
                {
                    while (!check(TokenKind::RParen) && !atEnd())
                    {
                        AttrArg nested;
                        if (check(TokenKind::IntLit))
                        {
                            nested.isInt = true;
                            nested.intVal = advance().intValue;
                        }
                        else if (check(TokenKind::StringLit))
                        {
                            nested.isString = true;
                            nested.strVal = advance().decodedString;
                        }
                        else if (check(TokenKind::Ident))
                        {
                            nested.ident = std::string(advance().spelling);
                        }
                        else
                        {
                            diags_.error(DiagID::InvalidAttribute, cur().range, "invalid nested attribute argument");
                            break;
                        }
                        arg.nested.push_back(std::move(nested));
                        if (!match(TokenKind::Comma))
                            break;
                    }
                    expect(TokenKind::RParen, "')'");
                }
            }
            else
            {
                diags_.error(DiagID::InvalidAttribute, cur().range, "invalid attribute argument");
                break;
            }
            attr.args.push_back(std::move(arg));
            if (!match(TokenKind::Comma))
                break;
        }
        expect(TokenKind::RParen, "')'");
    }

    attr.range.end = cur().range.end;
    expect(TokenKind::RBracket, "']'");
    return attr;
}

std::vector<Attribute> Parser::parseAttributes()
{
    std::vector<Attribute> attrs;
    while (check(TokenKind::HashLBrack))
    {
        attrs.push_back(parseOneAttribute());
    }
    return attrs;
}

// ---------------------------------------------------------------------------
// Translation Unit & Items
// ---------------------------------------------------------------------------

TranslationUnit *Parser::parseTranslationUnit()
{
    auto *tu = ctx_.create<TranslationUnit>();
    tu->mainFileID = fileID_;
    while (!atEnd())
    {
        Decl *d = parseItem();
        if (d)
            tu->decls.push_back(d);
    }
    return tu;
}

AbiKind Parser::parseAbiSpec()
{
    expect(TokenKind::KwExtern, "'extern'");
    if (!check(TokenKind::StringLit))
    {
        diags_.error(DiagID::InvalidAbi, cur().range, "expected ABI string literal (e.g. \"C\")");
        return AbiKind::C;
    }
    std::string abi = advance().decodedString;
    if (abi == "C")
        return AbiKind::C;
    diags_.warn(DiagID::UnknownAbiWarning, cur().range, "unsupported ABI '" + abi + "'; treating as \"C\"");
    return AbiKind::C;
}

Decl *Parser::parseItem()
{
    auto attrs = parseAttributes();
    auto *d = ctx_.create<Decl>();
    d->sourceFileID = fileID_;
    d->range.begin = cur().range.begin;

    switch (cur().kind)
    {
    case TokenKind::KwImport:
        d->kind = DeclKind::Import;
        d->importDecl = parseImportDecl(std::move(attrs));
        d->range = d->importDecl->range;
        return d;
    case TokenKind::KwStruct:
        d->kind = DeclKind::Struct;
        d->structDecl = parseStructDecl(std::move(attrs));
        d->range = d->structDecl->range;
        return d;
    case TokenKind::KwUnion:
        d->kind = DeclKind::Union;
        d->unionDecl = parseUnionDecl(std::move(attrs));
        d->range = d->unionDecl->range;
        return d;
    case TokenKind::KwEnum:
        d->kind = DeclKind::Enum;
        d->enumDecl = parseEnumDecl(std::move(attrs));
        d->range = d->enumDecl->range;
        return d;
    case TokenKind::KwType:
        d->kind = DeclKind::TypeAlias;
        d->typeAliasDecl = parseTypeAliasDecl(std::move(attrs));
        d->range = d->typeAliasDecl->range;
        return d;
    case TokenKind::KwConst:
        d->kind = DeclKind::Const;
        d->constDecl = parseConstDecl(std::move(attrs));
        d->range = d->constDecl->range;
        return d;
    case TokenKind::KwStatic:
        d->kind = DeclKind::Static;
        d->staticDecl = parseStaticDecl(std::move(attrs), false, AbiKind::Krust);
        d->range = d->staticDecl->range;
        return d;
    case TokenKind::KwImpl:
        d->kind = DeclKind::Impl;
        d->implBlock = parseImplBlock(std::move(attrs));
        d->range = d->implBlock->range;
        return d;
    case TokenKind::KwFn:
        d->kind = DeclKind::Function;
        d->fnDecl = parseFnDecl(std::move(attrs), AbiKind::Krust, false);
        d->range = d->fnDecl->range;
        return d;
    case TokenKind::KwExtern: {
        if (peek(1).kind == TokenKind::StringLit && peek(2).kind == TokenKind::LBrace)
        {
            d->kind = DeclKind::ExternBlock;
            d->externBlock = parseExternBlock(std::move(attrs));
            d->range = d->externBlock->range;
            return d;
        }
        AbiKind abi = parseAbiSpec();
        if (check(TokenKind::KwFn))
        {
            d->kind = DeclKind::Function;
            d->fnDecl = parseFnDecl(std::move(attrs), abi, false);
            d->range = d->fnDecl->range;
            return d;
        }
        if (check(TokenKind::KwStatic))
        {
            d->kind = DeclKind::Static;
            d->staticDecl = parseStaticDecl(std::move(attrs), true, abi);
            d->range = d->staticDecl->range;
            return d;
        }
        diags_.error(DiagID::ExpectedItem, cur().range, "expected 'fn', 'static', or '{' after extern ABI");
        synchronizeItem();
        return nullptr;
    }
    default:
        diags_.error(DiagID::ExpectedItem, cur().range,
                     "expected top-level item, found '" +
                         std::string(cur().spelling.empty() ? tokenKindName(cur().kind) : cur().spelling) + "'");
        advance();
        synchronizeItem();
        return nullptr;
    }
}

ImportDecl *Parser::parseImportDecl(std::vector<Attribute> attrs)
{
    auto *imp = ctx_.create<ImportDecl>();
    imp->rawAttrs = std::move(attrs);
    imp->range.begin = cur().range.begin;
    expect(TokenKind::KwImport);
    if (check(TokenKind::StringLit))
    {
        Token t = advance();
        imp->path = t.decodedString;
        imp->pathRange = t.range;
    }
    else
    {
        diags_.error(DiagID::ExpectedToken, cur().range, "expected string literal path after 'import'");
    }
    imp->range.end = cur().range.end;
    expect(TokenKind::Semi, "';'");
    return imp;
}

std::vector<GenericParam> Parser::parseGenericParams()
{
    std::vector<GenericParam> params;
    if (!match(TokenKind::Lt))
        return params;
    while (!check(TokenKind::Gt) && !check(TokenKind::Shr) && !atEnd())
    {
        GenericParam gp;
        gp.range.begin = cur().range.begin;
        if (match(TokenKind::KwConst))
        {
            gp.isConst = true;
            if (!check(TokenKind::Ident))
            {
                diags_.error(DiagID::ExpectedIdent, cur().range, "expected const generic parameter name");
                break;
            }
            gp.name = std::string(advance().spelling);
            expect(TokenKind::Colon, "':'");
            gp.constType = parseType();
            gp.range.end = gp.constType ? gp.constType->range.end : cur().range.end;
        }
        else
        {
            if (!check(TokenKind::Ident))
            {
                diags_.error(DiagID::ExpectedIdent, cur().range, "expected generic type parameter name");
                break;
            }
            Token t = advance();
            gp.name = std::string(t.spelling);
            gp.range = t.range;
        }
        params.push_back(gp);
        if (!match(TokenKind::Comma))
            break;
    }
    consumeClosingAngle();
    return params;
}

std::vector<GenericArg> Parser::parseGenericArgs(bool inTurbofish)
{
    (void)inTurbofish;
    std::vector<GenericArg> args;
    if (!match(TokenKind::Lt))
        return args;
    while (!check(TokenKind::Gt) && !check(TokenKind::Shr) && !check(TokenKind::GtEq) && !check(TokenKind::ShrEq) &&
           !atEnd())
    {
        GenericArg ga;
        ga.range.begin = cur().range.begin;
        // Const literal / unary '-' / '{ expr }' unambiguously starts a const generic arg
        if (cur().isAny(TokenKind::IntLit, TokenKind::KwTrue, TokenKind::KwFalse, TokenKind::ByteLit, TokenKind::Minus,
                        TokenKind::LBrace))
        {
            ga.isConst = true;
            if (check(TokenKind::LBrace))
            {
                ga.constExpr = parseBlockExpr();
            }
            else
            {
                // Parse a simple constant expression without consuming '>' or ','
                ga.constExpr = parseUnaryExpr(false);
            }
            ga.range.end = ga.constExpr ? ga.constExpr->range.end : cur().range.end;
        }
        else if (startsType(cur()))
        {
            ga.isConst = false;
            ga.typeArg = parseType();
            ga.range.end = ga.typeArg ? ga.typeArg->range.end : cur().range.end;
        }
        else
        {
            diags_.error(DiagID::InvalidGenericArg, cur().range, "expected type or constant generic argument");
            break;
        }
        args.push_back(ga);
        if (!match(TokenKind::Comma))
            break;
    }
    consumeClosingAngle();
    return args;
}

std::vector<GenericArg> Parser::parseTurbofish()
{
    if (check(TokenKind::ColonColon) && peek(1).kind == TokenKind::Lt)
    {
        advance(); // consume '::'
        return parseGenericArgs(true);
    }
    return {};
}

void Parser::parseRecordFields(std::vector<FieldDecl> &outFields, const char *errMsg)
{
    expect(TokenKind::LBrace, "'{'");
    while (!check(TokenKind::RBrace) && !atEnd())
    {
        FieldDecl fd;
        fd.attrs = parseAttributes();
        fd.range.begin = cur().range.begin;
        if (check(TokenKind::KwStruct) && peek(1).kind == TokenKind::LBrace)
        {
            advance(); // 'struct'
            auto *anon = ctx_.create<StructDecl>();
            anon->rawAttrs = fd.attrs;
            anon->isAnonymous = true;
            anon->name = "__anon_s_" + std::to_string(anonCounter_++);
            anon->range.begin = fd.range.begin;
            parseRecordFields(anon->fields, "expected field name");
            anon->range.end = tokens_[pos_ > 0 ? pos_ - 1 : 0].range.end;
            fd.isAnonymous = true;
            fd.anonStruct = anon;
            fd.range.end = anon->range.end;
            outFields.push_back(std::move(fd));
            match(TokenKind::Comma);
            continue;
        }
        if (check(TokenKind::KwUnion) && peek(1).kind == TokenKind::LBrace)
        {
            advance(); // 'union'
            auto *anon = ctx_.create<UnionDecl>();
            anon->rawAttrs = fd.attrs;
            anon->isAnonymous = true;
            anon->name = "__anon_u_" + std::to_string(anonCounter_++);
            anon->range.begin = fd.range.begin;
            parseRecordFields(anon->fields, "expected union field name");
            anon->range.end = tokens_[pos_ > 0 ? pos_ - 1 : 0].range.end;
            fd.isAnonymous = true;
            fd.anonUnion = anon;
            fd.range.end = anon->range.end;
            outFields.push_back(std::move(fd));
            match(TokenKind::Comma);
            continue;
        }
        if (!check(TokenKind::Ident))
        {
            diags_.error(DiagID::ExpectedIdent, cur().range, errMsg);
            synchronizeStmt();
            break;
        }
        fd.name = std::string(advance().spelling);
        expect(TokenKind::Colon, "':'");
        fd.type = parseType();
        fd.range.end = fd.type ? fd.type->range.end : cur().range.end;
        outFields.push_back(std::move(fd));
        if (!match(TokenKind::Comma))
            break;
    }
    expect(TokenKind::RBrace, "'}'");
}

StructDecl *Parser::parseStructDecl(std::vector<Attribute> attrs)
{
    auto *sd = ctx_.create<StructDecl>();
    sd->rawAttrs = std::move(attrs);
    sd->range.begin = cur().range.begin;
    expect(TokenKind::KwStruct);
    if (!check(TokenKind::Ident))
    {
        diags_.error(DiagID::ExpectedIdent, cur().range, "expected struct name");
    }
    else
    {
        Token t = advance();
        sd->name = std::string(t.spelling);
        sd->nameRange = t.range;
    }
    if (check(TokenKind::Lt))
    {
        sd->genericParams = parseGenericParams();
    }
    if (match(TokenKind::Semi))
    {
        sd->isOpaque = true;
        sd->range.end = tokens_[pos_ > 0 ? pos_ - 1 : 0].range.end;
        return sd;
    }
    parseRecordFields(sd->fields, "expected field name");
    sd->range.end = tokens_[pos_ > 0 ? pos_ - 1 : 0].range.end;
    return sd;
}

UnionDecl *Parser::parseUnionDecl(std::vector<Attribute> attrs)
{
    auto *ud = ctx_.create<UnionDecl>();
    ud->rawAttrs = std::move(attrs);
    ud->range.begin = cur().range.begin;
    expect(TokenKind::KwUnion);
    if (!check(TokenKind::Ident))
    {
        diags_.error(DiagID::ExpectedIdent, cur().range, "expected union name");
    }
    else
    {
        Token t = advance();
        ud->name = std::string(t.spelling);
        ud->nameRange = t.range;
    }
    if (check(TokenKind::Lt))
    {
        ud->genericParams = parseGenericParams();
    }
    if (match(TokenKind::Semi))
    {
        ud->isOpaque = true;
        ud->range.end = tokens_[pos_ > 0 ? pos_ - 1 : 0].range.end;
        return ud;
    }
    parseRecordFields(ud->fields, "expected union field name");
    ud->range.end = tokens_[pos_ > 0 ? pos_ - 1 : 0].range.end;
    return ud;
}

EnumDecl *Parser::parseEnumDecl(std::vector<Attribute> attrs)
{
    auto *ed = ctx_.create<EnumDecl>();
    ed->rawAttrs = std::move(attrs);
    ed->range.begin = cur().range.begin;
    expect(TokenKind::KwEnum);
    if (!check(TokenKind::Ident))
    {
        diags_.error(DiagID::ExpectedIdent, cur().range, "expected enum name");
    }
    else
    {
        Token t = advance();
        ed->name = std::string(t.spelling);
        ed->nameRange = t.range;
    }
    expect(TokenKind::Colon, "':' and underlying integer type (e.g. ': i32')");
    ed->underlyingType = parseType();
    expect(TokenKind::LBrace, "'{'");
    while (!check(TokenKind::RBrace) && !atEnd())
    {
        EnumVariantDecl vd;
        if (!check(TokenKind::Ident))
        {
            diags_.error(DiagID::ExpectedIdent, cur().range, "expected enum variant name");
            break;
        }
        Token vt = advance();
        vd.name = std::string(vt.spelling);
        vd.range = vt.range;
        if (match(TokenKind::Eq))
        {
            vd.valueExpr = parseExpr(false);
            if (vd.valueExpr)
                vd.range.end = vd.valueExpr->range.end;
        }
        ed->variants.push_back(vd);
        if (!match(TokenKind::Comma))
            break;
    }
    ed->range.end = cur().range.end;
    expect(TokenKind::RBrace, "'}'");
    return ed;
}

TypeAliasDecl *Parser::parseTypeAliasDecl(std::vector<Attribute> attrs)
{
    auto *ta = ctx_.create<TypeAliasDecl>();
    ta->rawAttrs = std::move(attrs);
    ta->range.begin = cur().range.begin;
    expect(TokenKind::KwType);
    if (!check(TokenKind::Ident))
    {
        diags_.error(DiagID::ExpectedIdent, cur().range, "expected type alias name");
    }
    else
    {
        Token t = advance();
        ta->name = std::string(t.spelling);
        ta->nameRange = t.range;
    }
    if (check(TokenKind::Lt))
    {
        ta->genericParams = parseGenericParams();
    }
    expect(TokenKind::Eq, "'='");
    ta->targetType = parseType();
    ta->range.end = cur().range.end;
    expect(TokenKind::Semi, "';'");
    return ta;
}

ConstDecl *Parser::parseConstDecl(std::vector<Attribute> attrs)
{
    auto *cd = ctx_.create<ConstDecl>();
    cd->rawAttrs = std::move(attrs);
    cd->range.begin = cur().range.begin;
    expect(TokenKind::KwConst);
    if (!check(TokenKind::Ident))
    {
        diags_.error(DiagID::ExpectedIdent, cur().range, "expected constant name");
    }
    else
    {
        Token t = advance();
        cd->name = std::string(t.spelling);
        cd->nameRange = t.range;
    }
    expect(TokenKind::Colon, "':'");
    cd->type = parseType();
    expect(TokenKind::Eq, "'='");
    cd->valueExpr = parseExpr(true);
    cd->range.end = cur().range.end;
    expect(TokenKind::Semi, "';'");
    return cd;
}

StaticDecl *Parser::parseStaticDecl(std::vector<Attribute> attrs, bool isExtern, AbiKind abi)
{
    auto *sd = ctx_.create<StaticDecl>();
    sd->rawAttrs = std::move(attrs);
    sd->isExtern = isExtern;
    sd->abi = abi;
    sd->sourceFileID = fileID_;
    sd->range.begin = cur().range.begin;
    expect(TokenKind::KwStatic);
    if (!check(TokenKind::Ident))
    {
        diags_.error(DiagID::ExpectedIdent, cur().range, "expected static variable name");
    }
    else
    {
        Token t = advance();
        sd->name = std::string(t.spelling);
        sd->nameRange = t.range;
    }
    expect(TokenKind::Colon, "':'");
    sd->type = parseType();
    if (isExtern)
    {
        if (match(TokenKind::Eq))
        {
            diags_.error(DiagID::UnexpectedToken, cur().range, "extern static cannot have an initializer");
            parseExpr(true);
        }
    }
    else
    {
        expect(TokenKind::Eq, "'='");
        sd->initExpr = parseExpr(true);
    }
    sd->range.end = cur().range.end;
    expect(TokenKind::Semi, "';'");
    return sd;
}

FnDecl *Parser::parseFnDecl(std::vector<Attribute> attrs, AbiKind abi, bool isExternDecl)
{
    auto *fn = ctx_.create<FnDecl>();
    fn->rawAttrs = std::move(attrs);
    fn->abi = abi;
    fn->isExtern = isExternDecl;
    fn->sourceFileID = fileID_;
    fn->range.begin = cur().range.begin;

    expect(TokenKind::KwFn);
    if (!check(TokenKind::Ident))
    {
        diags_.error(DiagID::ExpectedIdent, cur().range, "expected function name");
    }
    else
    {
        Token t = advance();
        fn->name = std::string(t.spelling);
        fn->nameRange = t.range;
    }
    if (!isExternDecl && check(TokenKind::Lt))
    {
        fn->genericParams = parseGenericParams();
    }

    expect(TokenKind::LParen, "'('");
    while (!check(TokenKind::RParen) && !atEnd())
    {
        if (match(TokenKind::Ellipsis))
        {
            fn->isVariadic = true;
            break;
        }
        ParamDecl p;
        if (!check(TokenKind::Ident))
        {
            diags_.error(DiagID::ExpectedIdent, cur().range, "expected parameter name");
            break;
        }
        Token pt = advance();
        p.name = std::string(pt.spelling);
        p.range = pt.range;
        expect(TokenKind::Colon, "':'");
        p.type = parseType();
        if (p.type)
            p.range.end = p.type->range.end;
        fn->params.push_back(std::move(p));
        if (!match(TokenKind::Comma))
            break;
    }
    expect(TokenKind::RParen, "')'");

    if (match(TokenKind::Arrow))
    {
        fn->retType = parseType();
    }

    if (isExternDecl)
    {
        fn->range.end = cur().range.end;
        expect(TokenKind::Semi, "';'");
    }
    else
    {
        fn->body = parseBlockExpr();
        fn->range.end = fn->body ? fn->body->range.end : cur().range.end;
    }
    return fn;
}

ExternBlock *Parser::parseExternBlock(std::vector<Attribute> attrs)
{
    auto *eb = ctx_.create<ExternBlock>();
    eb->rawAttrs = std::move(attrs);
    eb->range.begin = cur().range.begin;
    eb->abi = parseAbiSpec();
    expect(TokenKind::LBrace, "'{'");
    while (!check(TokenKind::RBrace) && !atEnd())
    {
        auto itemAttrs = parseAttributes();
        if (match(TokenKind::KwExtern))
        {
            if (check(TokenKind::KwStatic))
            {
                eb->statics.push_back(parseStaticDecl(std::move(itemAttrs), true, eb->abi));
            }
            else if (check(TokenKind::KwFn))
            {
                eb->functions.push_back(parseFnDecl(std::move(itemAttrs), eb->abi, true));
            }
            else
            {
                diags_.error(DiagID::ExpectedItem, cur().range, "expected 'static' or 'fn' in extern block");
                synchronizeStmt();
            }
        }
        else if (check(TokenKind::KwStatic))
        {
            eb->statics.push_back(parseStaticDecl(std::move(itemAttrs), true, eb->abi));
        }
        else if (check(TokenKind::KwFn))
        {
            eb->functions.push_back(parseFnDecl(std::move(itemAttrs), eb->abi, true));
        }
        else
        {
            diags_.error(DiagID::ExpectedItem, cur().range, "expected 'extern static' or 'fn' inside extern block");
            advance();
            synchronizeStmt();
        }
    }
    eb->range.end = cur().range.end;
    expect(TokenKind::RBrace, "'}'");
    return eb;
}

ImplBlock *Parser::parseImplBlock(std::vector<Attribute> attrs)
{
    auto *impl = ctx_.create<ImplBlock>();
    impl->rawAttrs = std::move(attrs);
    impl->range.begin = cur().range.begin;
    expect(TokenKind::KwImpl);
    if (check(TokenKind::Lt))
    {
        impl->genericParams = parseGenericParams();
    }
    impl->targetType = parseType();
    expect(TokenKind::LBrace, "'{'");
    while (!check(TokenKind::RBrace) && !atEnd())
    {
        auto mattrs = parseAttributes();
        if (!check(TokenKind::KwFn))
        {
            diags_.error(DiagID::ExpectedItem, cur().range, "expected method declaration 'fn' inside impl block");
            advance();
            synchronizeStmt();
            continue;
        }
        impl->methods.push_back(parseMethodDecl(std::move(mattrs)));
    }
    impl->range.end = cur().range.end;
    expect(TokenKind::RBrace, "'}'");
    return impl;
}

MethodDecl *Parser::parseMethodDecl(std::vector<Attribute> attrs)
{
    auto *m = ctx_.create<MethodDecl>();
    m->rawAttrs = std::move(attrs);
    m->sourceFileID = fileID_;
    m->range.begin = cur().range.begin;
    expect(TokenKind::KwFn);
    if (!check(TokenKind::Ident))
    {
        diags_.error(DiagID::ExpectedIdent, cur().range, "expected method name");
    }
    else
    {
        Token t = advance();
        m->name = std::string(t.spelling);
        m->nameRange = t.range;
    }
    if (check(TokenKind::Lt))
    {
        m->genericParams = parseGenericParams();
    }
    expect(TokenKind::LParen, "'('");

    bool firstParam = true;
    while (!check(TokenKind::RParen) && !atEnd())
    {
        if (firstParam)
        {
            firstParam = false;
            // Check valid receivers: self, *self
            if (check(TokenKind::KwSelf))
            {
                m->receiver = ReceiverKind::SelfValue;
                m->receiverRange = advance().range;
                if (!match(TokenKind::Comma))
                    break;
                continue;
            }
            if (check(TokenKind::Star) && peek(1).kind == TokenKind::KwSelf)
            {
                m->receiver = ReceiverKind::SelfPtr;
                SourceLocation begin = advance().range.begin;
                SourceLocation end = advance().range.end;
                m->receiverRange = {begin, end};
                if (!match(TokenKind::Comma))
                    break;
                continue;
            }
            // Explicitly catch forbidden &self and const *self with clear diagnostic
            if (check(TokenKind::Amp) && peek(1).kind == TokenKind::KwSelf)
            {
                SourceLocation begin = advance().range.begin;
                SourceLocation end = advance().range.end;
                diags_.error(DiagID::InvalidReceiver, {begin, end},
                             "receiver '&self' is not allowed in Krust; use 'self' or '*self'");
                m->receiver = ReceiverKind::SelfPtr;
                if (!match(TokenKind::Comma))
                    break;
                continue;
            }
            if (check(TokenKind::KwConst) && peek(1).kind == TokenKind::Star && peek(2).kind == TokenKind::KwSelf)
            {
                SourceLocation begin = advance().range.begin;
                advance();
                SourceLocation end = advance().range.end;
                diags_.error(DiagID::InvalidReceiver, {begin, end},
                             "receiver 'const *self' is not allowed in Krust; use 'self' or '*self'");
                m->receiver = ReceiverKind::SelfPtr;
                if (!match(TokenKind::Comma))
                    break;
                continue;
            }
        }
        if (match(TokenKind::Ellipsis))
        {
            m->isVariadic = true;
            break;
        }
        ParamDecl p;
        if (!check(TokenKind::Ident))
        {
            diags_.error(DiagID::ExpectedIdent, cur().range, "expected parameter name");
            break;
        }
        Token pt = advance();
        p.name = std::string(pt.spelling);
        p.range = pt.range;
        expect(TokenKind::Colon, "':'");
        p.type = parseType();
        if (p.type)
            p.range.end = p.type->range.end;
        m->params.push_back(std::move(p));
        if (!match(TokenKind::Comma))
            break;
    }
    expect(TokenKind::RParen, "')'");

    if (match(TokenKind::Arrow))
    {
        m->retType = parseType();
    }
    m->body = parseBlockExpr();
    m->range.end = m->body ? m->body->range.end : cur().range.end;
    return m;
}

// ---------------------------------------------------------------------------
// Types
// ---------------------------------------------------------------------------

bool Parser::startsType(const Token &t) const
{
    return t.isAny(TokenKind::Star, TokenKind::KwConst, TokenKind::LBracket, TokenKind::KwFn, TokenKind::KwExtern,
                   TokenKind::LParen, TokenKind::Ident, TokenKind::KwVoid, TokenKind::KwVaList, TokenKind::KwSelfType);
}

TypeExpr *Parser::parseType()
{
    NestingGuard guard(*this);
    auto *te = ctx_.create<TypeExpr>();
    te->range.begin = cur().range.begin;
    if (nesting_ > kMaxNesting)
    {
        reportTooDeep();
        return te; // defaults to the unit type
    }

    if (match(TokenKind::KwConst))
    {
        expect(TokenKind::Star, "'*' after 'const' in pointer type");
        te->kind = TypeExprKind::ConstPtr;
        te->pointee = parseType();
        te->range.end = te->pointee ? te->pointee->range.end : cur().range.end;
        return te;
    }
    if (match(TokenKind::Star))
    {
        te->kind = TypeExprKind::Ptr;
        te->pointee = parseType();
        te->range.end = te->pointee ? te->pointee->range.end : cur().range.end;
        return te;
    }
    if (match(TokenKind::LBracket))
    {
        te->kind = TypeExprKind::Array;
        te->elemType = parseType();
        expect(TokenKind::Semi, "';'");
        te->arrayLen = parseExpr(true);
        te->range.end = cur().range.end;
        expect(TokenKind::RBracket, "']'");
        return te;
    }
    if (match(TokenKind::LParen))
    {
        te->kind = TypeExprKind::Unit;
        te->range.end = cur().range.end;
        expect(TokenKind::RParen, "')' for unit type '()'");
        return te;
    }
    if (check(TokenKind::KwFn) || (check(TokenKind::KwExtern) && peek(1).kind == TokenKind::StringLit))
    {
        te->kind = TypeExprKind::FnPtr;
        if (check(TokenKind::KwExtern))
        {
            te->abi = parseAbiSpec();
        }
        expect(TokenKind::KwFn, "'fn'");
        expect(TokenKind::LParen, "'('");
        while (!check(TokenKind::RParen) && !atEnd())
        {
            if (match(TokenKind::Ellipsis))
            {
                te->isVariadic = true;
                break;
            }
            te->paramTypes.push_back(parseType());
            if (!match(TokenKind::Comma))
                break;
        }
        expect(TokenKind::RParen, "')'");
        if (match(TokenKind::Arrow))
        {
            te->retType = parseType();
        }
        te->range.end = te->retType ? te->retType->range.end : cur().range.end;
        return te;
    }
    if (cur().isAny(TokenKind::Ident, TokenKind::KwVoid, TokenKind::KwVaList, TokenKind::KwSelfType))
    {
        te->kind = TypeExprKind::Named;
        while (true)
        {
            PathSegment seg;
            Token nt = advance();
            seg.name = std::string(nt.spelling);
            seg.range = nt.range;
            if (check(TokenKind::Lt))
            {
                seg.genericArgs = parseGenericArgs(false);
            }
            te->path.push_back(std::move(seg));
            if (match(TokenKind::ColonColon))
            {
                if (!cur().isAny(TokenKind::Ident, TokenKind::KwSelfType))
                {
                    diags_.error(DiagID::ExpectedIdent, cur().range, "expected path segment after '::'");
                    break;
                }
                continue;
            }
            break;
        }
        te->range.end = te->path.back().range.end;
        return te;
    }

    diags_.error(DiagID::ExpectedType, cur().range,
                 "expected type, found '" +
                     std::string(cur().spelling.empty() ? tokenKindName(cur().kind) : cur().spelling) + "'");
    te->kind = TypeExprKind::Named;
    return te;
}

// ---------------------------------------------------------------------------
// Statements & Blocks
// ---------------------------------------------------------------------------

bool Parser::isBlockLikeExpr(const Expr *e)
{
    if (!e)
        return false;
    return e->kind == ExprKind::Block || e->kind == ExprKind::If || e->kind == ExprKind::While ||
           e->kind == ExprKind::Loop || e->kind == ExprKind::Match;
}

void Parser::reportTooDeep()
{
    if (!tooDeep_)
    {
        diags_.error(DiagID::NestingTooDeep, cur().range, "expression or type is nested too deeply");
        tooDeep_ = true;
    }
    pos_ = tokens_.size() - 1; // skip to end of file
}

Expr *Parser::tooDeepExpr()
{
    reportTooDeep();
    auto *e = ctx_.create<Expr>();
    e->kind = ExprKind::IntLit;
    e->range = cur().range;
    return e;
}

Expr *Parser::parseBlockExpr()
{
    NestingGuard guard(*this);
    if (nesting_ > kMaxNesting)
        return tooDeepExpr();
    auto *blk = ctx_.create<Expr>();
    blk->kind = ExprKind::Block;
    blk->range.begin = cur().range.begin;
    expect(TokenKind::LBrace, "'{'");

    while (!check(TokenKind::RBrace) && !atEnd())
    {
        // Statement-leading keywords
        if (cur().isAny(TokenKind::KwLet, TokenKind::KwReturn, TokenKind::KwBreak, TokenKind::KwContinue,
                        TokenKind::KwConst, TokenKind::Semi))
        {
            Stmt *s = parseStmt();
            if (s)
                blk->stmts.push_back(s);
            continue;
        }

        Expr *e = nullptr;
        if (cur().isAny(TokenKind::KwIf, TokenKind::KwWhile, TokenKind::KwLoop, TokenKind::KwMatch, TokenKind::LBrace))
        {
            // Stop unparenthesized block-like statements at '}' so leading '*', '-', '&'
            // on the following statement cannot attach as binary operators.
            e = parsePrimaryExpr(true);
        }
        else
        {
            e = parseExpr(true);
        }
        if (!e)
        {
            synchronizeStmt();
            continue;
        }

        if (match(TokenKind::Semi))
        {
            auto *s = ctx_.create<Stmt>();
            s->kind = StmtKind::Expr;
            s->expr = e;
            s->hasSemi = true;
            s->range = e->range;
            blk->stmts.push_back(s);
            continue;
        }

        if (check(TokenKind::RBrace))
        {
            blk->tailExpr = e;
            break;
        }

        if (isBlockLikeExpr(e))
        {
            auto *s = ctx_.create<Stmt>();
            s->kind = StmtKind::Expr;
            s->expr = e;
            s->hasSemi = false;
            s->range = e->range;
            blk->stmts.push_back(s);
            continue;
        }

        diags_.error(DiagID::ExpectedToken, cur().range, "expected ';' or '}' after expression");
        auto *s = ctx_.create<Stmt>();
        s->kind = StmtKind::Expr;
        s->expr = e;
        s->range = e->range;
        blk->stmts.push_back(s);
        synchronizeStmt();
    }

    blk->range.end = cur().range.end;
    expect(TokenKind::RBrace, "'}'");
    return blk;
}

Stmt *Parser::parseStmt()
{
    auto *s = ctx_.create<Stmt>();
    s->range.begin = cur().range.begin;

    if (match(TokenKind::Semi))
    {
        s->kind = StmtKind::Empty;
        return s;
    }
    if (check(TokenKind::KwLet))
    {
        return parseLetStmt();
    }
    if (match(TokenKind::KwReturn))
    {
        s->kind = StmtKind::Return;
        if (!check(TokenKind::Semi))
        {
            s->expr = parseExpr(true);
        }
        s->range.end = cur().range.end;
        expect(TokenKind::Semi, "';'");
        s->hasSemi = true;
        return s;
    }
    if (match(TokenKind::KwBreak))
    {
        s->kind = StmtKind::Break;
        if (!check(TokenKind::Semi))
        {
            s->expr = parseExpr(true);
        }
        s->range.end = cur().range.end;
        expect(TokenKind::Semi, "';'");
        s->hasSemi = true;
        return s;
    }
    if (match(TokenKind::KwContinue))
    {
        s->kind = StmtKind::Continue;
        s->range.end = cur().range.end;
        expect(TokenKind::Semi, "';'");
        s->hasSemi = true;
        return s;
    }
    if (check(TokenKind::KwConst))
    {
        s->kind = StmtKind::ConstItem;
        s->constDecl = parseConstDecl({});
        s->range = s->constDecl->range;
        return s;
    }
    s->kind = StmtKind::Expr;
    s->expr = parseExpr(true);
    if (!isBlockLikeExpr(s->expr))
    {
        s->hasSemi = expect(TokenKind::Semi, "';'");
    }
    else
    {
        s->hasSemi = match(TokenKind::Semi);
    }
    return s;
}

Stmt *Parser::parseLetStmt()
{
    auto *s = ctx_.create<Stmt>();
    s->kind = StmtKind::Let;
    s->range.begin = cur().range.begin;
    expect(TokenKind::KwLet);

    if (check(TokenKind::Ident))
    {
        Token nt = advance();
        if (nt.spelling == "_")
        {
            s->isWildcard = true;
        }
        s->varName = std::string(nt.spelling);
        s->nameRange = nt.range;
    }
    else
    {
        diags_.error(DiagID::ExpectedIdent, cur().range, "expected variable name or '_' after 'let'");
    }

    if (match(TokenKind::Colon))
    {
        s->varType = parseType();
    }
    if (match(TokenKind::Eq))
    {
        s->initExpr = parseExpr(true);
    }
    s->range.end = cur().range.end;
    expect(TokenKind::Semi, "';'");
    s->hasSemi = true;
    return s;
}

// ---------------------------------------------------------------------------
// Expressions (Pratt precedence climbing)
// ---------------------------------------------------------------------------

int Parser::binaryPrecedence(TokenKind op)
{
    switch (op)
    {
    case TokenKind::PipePipe:
        return 10;
    case TokenKind::AmpAmp:
        return 20;
    case TokenKind::EqEq:
    case TokenKind::BangEq:
    case TokenKind::Lt:
    case TokenKind::LtEq:
    case TokenKind::Gt:
    case TokenKind::GtEq:
        return 30;
    case TokenKind::Pipe:
        return 40;
    case TokenKind::Caret:
        return 50;
    case TokenKind::Amp:
        return 60;
    case TokenKind::Shl:
    case TokenKind::Shr:
        return 70;
    case TokenKind::Plus:
    case TokenKind::Minus:
        return 80;
    case TokenKind::Star:
    case TokenKind::Slash:
    case TokenKind::Percent:
        return 90;
    default:
        return -1;
    }
}

Expr *Parser::parseExpr(bool allowStructInit)
{
    return parseAssignExpr(allowStructInit);
}

Expr *Parser::parseAssignExpr(bool allowStructInit)
{
    NestingGuard guard(*this);
    if (nesting_ > kMaxNesting)
        return tooDeepExpr();
    Expr *lhs = parseBinaryExpr(0, allowStructInit);
    if (!lhs)
        return nullptr;
    if (isAssignOp(cur().kind))
    {
        Token op = advance();
        Expr *rhs = parseAssignExpr(allowStructInit);
        auto *bin = ctx_.create<Expr>();
        bin->kind = ExprKind::Binary;
        bin->op = op.kind;
        bin->lhs = lhs;
        bin->rhs = rhs;
        bin->range = SourceRange::merge(lhs->range, rhs ? rhs->range : op.range);
        return bin;
    }
    return lhs;
}

Expr *Parser::parseBinaryExpr(int minPrec, bool allowStructInit)
{
    Expr *lhs = parseCastExpr(allowStructInit);
    if (!lhs)
        return nullptr;

    unsigned chain = 0;
    while (true)
    {
        int prec = binaryPrecedence(cur().kind);
        if (prec < minPrec)
            break;
        if (++chain > kMaxOperatorChain)
        {
            reportTooDeep();
            break;
        }

        Token op = advance();
        int nextMinPrec = prec + 1;
        Expr *rhs = parseBinaryExpr(nextMinPrec, allowStructInit);
        auto *bin = ctx_.create<Expr>();
        bin->kind = ExprKind::Binary;
        bin->op = op.kind;
        bin->lhs = lhs;
        bin->rhs = rhs;
        bin->range = SourceRange::merge(lhs->range, rhs ? rhs->range : op.range);
        lhs = bin;

        // Disallow chained comparison operators (a < b < c)
        if (prec == 30 && binaryPrecedence(cur().kind) == 30)
        {
            diags_.error(DiagID::UnexpectedToken, cur().range,
                         "chained comparison operators are not allowed; use parentheses or '&&'");
        }
    }
    return lhs;
}

Expr *Parser::parseCastExpr(bool allowStructInit)
{
    Expr *e = parseUnaryExpr(allowStructInit);
    unsigned chain = 0;
    while (e && match(TokenKind::KwAs))
    {
        if (++chain > kMaxNesting)
        {
            reportTooDeep();
            break;
        }
        TypeExpr *target = parseType();
        auto *cast = ctx_.create<Expr>();
        cast->kind = ExprKind::Cast;
        cast->lhs = e;
        cast->castType = target;
        cast->range = SourceRange::merge(e->range, target ? target->range : e->range);
        e = cast;
    }
    return e;
}

Expr *Parser::parseUnaryExpr(bool allowStructInit)
{
    NestingGuard guard(*this);
    if (nesting_ > kMaxNesting)
        return tooDeepExpr();
    if (cur().isAny(TokenKind::Minus, TokenKind::Bang, TokenKind::Star, TokenKind::Amp))
    {
        Token op = advance();
        Expr *operand = parseUnaryExpr(allowStructInit);
        auto *u = ctx_.create<Expr>();
        u->kind = ExprKind::Unary;
        u->op = op.kind;
        u->lhs = operand;
        u->range = SourceRange::merge(op.range, operand ? operand->range : op.range);
        return u;
    }
    return parsePostfixExpr(allowStructInit);
}

std::vector<Expr *> Parser::parseCallArgs()
{
    std::vector<Expr *> args;
    expect(TokenKind::LParen, "'('");
    while (!check(TokenKind::RParen) && !atEnd())
    {
        Expr *a = parseExpr(true);
        if (a)
            args.push_back(a);
        if (!match(TokenKind::Comma))
            break;
    }
    expect(TokenKind::RParen, "')'");
    return args;
}

Expr *Parser::parsePostfixExpr(bool allowStructInit)
{
    Expr *e = parsePrimaryExpr(allowStructInit);
    // Do not attach postfix call/index/member directly onto unparenthesized block-like
    // expressions (e.g. `if cond { return; }\n(a & b) != 0`).
    if (isBlockLikeExpr(e))
        return e;
    while (e)
    {
        if (check(TokenKind::Dot) || check(TokenKind::Arrow))
        {
            bool isArrow = (advance().kind == TokenKind::Arrow);
            if (!check(TokenKind::Ident))
            {
                diags_.error(DiagID::ExpectedIdent, cur().range, "expected member or method name");
                break;
            }
            Token nameTok = advance();
            auto gargs = parseTurbofish();
            if (check(TokenKind::LParen))
            {
                auto args = parseCallArgs();
                auto *mc = ctx_.create<Expr>();
                mc->kind = ExprKind::MethodCall;
                mc->lhs = e;
                mc->isArrow = isArrow;
                mc->memberName = std::string(nameTok.spelling);
                mc->memberRange = nameTok.range;
                mc->genericArgs = std::move(gargs);
                mc->args = std::move(args);
                mc->range = SourceRange::merge(e->range, tokens_[pos_ > 0 ? pos_ - 1 : 0].range);
                e = mc;
            }
            else
            {
                auto *mem = ctx_.create<Expr>();
                mem->kind = ExprKind::Member;
                mem->lhs = e;
                mem->isArrow = isArrow;
                mem->memberName = std::string(nameTok.spelling);
                mem->memberRange = nameTok.range;
                mem->range = SourceRange::merge(e->range, nameTok.range);
                e = mem;
            }
        }
        else if (match(TokenKind::LBracket))
        {
            Expr *idx = parseExpr(true);
            SourceLocation endLoc = cur().range.end;
            expect(TokenKind::RBracket, "']'");
            auto *ie = ctx_.create<Expr>();
            ie->kind = ExprKind::Index;
            ie->lhs = e;
            ie->rhs = idx;
            ie->range = {e->range.begin, endLoc};
            e = ie;
        }
        else if (check(TokenKind::LParen))
        {
            auto args = parseCallArgs();
            auto *ce = ctx_.create<Expr>();
            ce->kind = ExprKind::Call;
            ce->callee = e;
            ce->args = std::move(args);
            ce->range = SourceRange::merge(e->range, tokens_[pos_ > 0 ? pos_ - 1 : 0].range);
            e = ce;
        }
        else
        {
            break;
        }
    }
    return e;
}

Expr *Parser::parsePrimaryExpr(bool allowStructInit)
{
    switch (cur().kind)
    {
    case TokenKind::IntLit: {
        Token t = advance();
        auto *e = ctx_.create<Expr>();
        e->kind = ExprKind::IntLit;
        e->range = t.range;
        e->intVal = t.intValue;
        e->numSuffix = t.numSuffix;
        return e;
    }
    case TokenKind::FloatLit: {
        Token t = advance();
        auto *e = ctx_.create<Expr>();
        e->kind = ExprKind::FloatLit;
        e->range = t.range;
        e->floatVal = t.floatValue;
        e->numSuffix = t.numSuffix;
        return e;
    }
    case TokenKind::KwTrue:
    case TokenKind::KwFalse: {
        Token t = advance();
        auto *e = ctx_.create<Expr>();
        e->kind = ExprKind::BoolLit;
        e->range = t.range;
        e->boolVal = (t.kind == TokenKind::KwTrue);
        return e;
    }
    case TokenKind::ByteLit: {
        Token t = advance();
        auto *e = ctx_.create<Expr>();
        e->kind = ExprKind::ByteLit;
        e->range = t.range;
        e->byteVal = t.byteValue;
        return e;
    }
    case TokenKind::CStringLit: {
        Token t = advance();
        auto *e = ctx_.create<Expr>();
        e->kind = ExprKind::CStringLit;
        e->range = t.range;
        e->strVal = t.decodedString;
        return e;
    }
    case TokenKind::KwNull: {
        Token t = advance();
        auto *e = ctx_.create<Expr>();
        e->kind = ExprKind::Null;
        e->range = t.range;
        if (check(TokenKind::ColonColon) && peek(1).kind == TokenKind::Lt)
        {
            e->genericArgs = parseTurbofish();
            expect(TokenKind::LParen, "'(' after null::<T>");
            e->range.end = cur().range.end;
            expect(TokenKind::RParen, "')'");
        }
        else if (match(TokenKind::LParen))
        {
            e->range.end = cur().range.end;
            expect(TokenKind::RParen, "')'");
        }
        return e;
    }
    case TokenKind::KwSizeof:
        return parseSizeOrAlignOf(ExprKind::SizeOf);
    case TokenKind::KwAlignof:
        return parseSizeOrAlignOf(ExprKind::AlignOf);
    case TokenKind::KwOffsetof:
        return parseOffsetOf();
    case TokenKind::KwVaStart:
        return parseVaIntrinsic(ExprKind::VaStart);
    case TokenKind::KwVaArg:
        return parseVaIntrinsic(ExprKind::VaArg);
    case TokenKind::KwVaCopy:
        return parseVaIntrinsic(ExprKind::VaCopy);
    case TokenKind::KwVaEnd:
        return parseVaIntrinsic(ExprKind::VaEnd);
    case TokenKind::LBracket:
        return parseArrayExpr();
    case TokenKind::LBrace:
        return parseBlockExpr();
    case TokenKind::KwIf:
        return parseIfExpr();
    case TokenKind::KwWhile:
        return parseWhileExpr();
    case TokenKind::KwLoop:
        return parseLoopExpr();
    case TokenKind::KwMatch:
        return parseMatchExpr();
    case TokenKind::LParen: {
        SourceLocation begin = advance().range.begin;
        if (check(TokenKind::RParen))
        {
            // Empty unit literal ()
            SourceLocation end = advance().range.end;
            auto *e = ctx_.create<Expr>();
            e->kind = ExprKind::Block;
            e->range = {begin, end};
            return e;
        }
        Expr *inner = parseExpr(true);
        SourceLocation end = cur().range.end;
        expect(TokenKind::RParen, "')'");
        auto *p = ctx_.create<Expr>();
        p->kind = ExprKind::Paren;
        p->lhs = inner;
        p->range = {begin, end};
        return p;
    }
    case TokenKind::Ident:
    case TokenKind::KwSelf:
    case TokenKind::KwSelfType:
        return parsePathOrStructExpr(allowStructInit);
    default:
        diags_.error(DiagID::ExpectedExpr, cur().range,
                     "expected expression, found '" +
                         std::string(cur().spelling.empty() ? tokenKindName(cur().kind) : cur().spelling) + "'");
        return nullptr;
    }
}

Expr *Parser::parsePathOrStructExpr(bool allowStructInit)
{
    SourceLocation begin = cur().range.begin;
    std::vector<PathSegment> segs;

    while (true)
    {
        PathSegment seg;
        Token nt = advance();
        seg.name = std::string(nt.spelling);
        seg.range = nt.range;
        if (check(TokenKind::ColonColon) && peek(1).kind == TokenKind::Lt)
        {
            seg.genericArgs = parseTurbofish();
        }
        segs.push_back(std::move(seg));
        if (check(TokenKind::ColonColon) && peek(1).isAny(TokenKind::Ident, TokenKind::KwSelfType))
        {
            advance(); // consume '::'
            continue;
        }
        break;
    }

    SourceLocation end = segs.back().range.end;
    if (allowStructInit && check(TokenKind::LBrace))
    {
        auto *si = ctx_.create<Expr>();
        si->kind = ExprKind::StructInit;
        si->path = std::move(segs);
        si->range.begin = begin;
        advance(); // consume '{'
        while (!check(TokenKind::RBrace) && !atEnd())
        {
            FieldInit fi;
            if (!check(TokenKind::Ident))
            {
                diags_.error(DiagID::ExpectedFieldInit, cur().range, "expected field name in struct initializer");
                break;
            }
            Token ft = advance();
            fi.name = std::string(ft.spelling);
            fi.range = ft.range;
            if (match(TokenKind::Colon))
            {
                fi.value = parseExpr(true);
            }
            else
            {
                // Shorthand field init: Foo { x } -> Foo { x: x }
                auto *ve = ctx_.create<Expr>();
                ve->kind = ExprKind::Path;
                ve->range = ft.range;
                PathSegment vs;
                vs.name = fi.name;
                vs.range = ft.range;
                ve->path.push_back(std::move(vs));
                fi.value = ve;
            }
            if (fi.value)
                fi.range.end = fi.value->range.end;
            si->fieldInits.push_back(std::move(fi));
            if (!match(TokenKind::Comma))
                break;
        }
        si->range.end = cur().range.end;
        expect(TokenKind::RBrace, "'}'");
        return si;
    }

    auto *p = ctx_.create<Expr>();
    p->kind = ExprKind::Path;
    p->path = std::move(segs);
    p->range = {begin, end};
    return p;
}

Expr *Parser::parseIfExpr()
{
    NestingGuard guard(*this);
    if (nesting_ > kMaxNesting)
        return tooDeepExpr();
    auto *e = ctx_.create<Expr>();
    e->kind = ExprKind::If;
    e->range.begin = cur().range.begin;
    expect(TokenKind::KwIf);
    e->cond = parseExpr(false);
    e->thenBranch = parseBlockExpr();
    e->range.end = e->thenBranch ? e->thenBranch->range.end : cur().range.end;
    if (match(TokenKind::KwElse))
    {
        if (check(TokenKind::KwIf))
        {
            e->elseBranch = parseIfExpr();
        }
        else
        {
            e->elseBranch = parseBlockExpr();
        }
        if (e->elseBranch)
            e->range.end = e->elseBranch->range.end;
    }
    return e;
}

Expr *Parser::parseWhileExpr()
{
    auto *e = ctx_.create<Expr>();
    e->kind = ExprKind::While;
    e->range.begin = cur().range.begin;
    expect(TokenKind::KwWhile);
    e->cond = parseExpr(false);
    e->thenBranch = parseBlockExpr();
    e->range.end = e->thenBranch ? e->thenBranch->range.end : cur().range.end;
    return e;
}

Expr *Parser::parseLoopExpr()
{
    auto *e = ctx_.create<Expr>();
    e->kind = ExprKind::Loop;
    e->range.begin = cur().range.begin;
    expect(TokenKind::KwLoop);
    e->thenBranch = parseBlockExpr();
    e->range.end = e->thenBranch ? e->thenBranch->range.end : cur().range.end;
    return e;
}

Pattern *Parser::parsePattern()
{
    Pattern *first = parseSinglePattern();
    if (!check(TokenKind::Pipe))
        return first;
    auto *orPat = ctx_.create<Pattern>();
    orPat->kind = PatternKind::Or;
    orPat->range.begin = first->range.begin;
    orPat->alternatives.push_back(first);
    while (match(TokenKind::Pipe))
    {
        Pattern *alt = parseSinglePattern();
        orPat->alternatives.push_back(alt);
        orPat->range.end = alt->range.end;
    }
    return orPat;
}

Pattern *Parser::parseSinglePattern()
{
    auto *p = ctx_.create<Pattern>();
    p->range = cur().range;

    if (check(TokenKind::Ident) && cur().spelling == "_")
    {
        p->kind = PatternKind::Wildcard;
        p->range = advance().range;
        return p;
    }
    if (check(TokenKind::KwTrue) || check(TokenKind::KwFalse))
    {
        Token t = advance();
        p->kind = PatternKind::Bool;
        p->boolVal = (t.kind == TokenKind::KwTrue);
        p->range = t.range;
        return p;
    }
    if (check(TokenKind::ByteLit))
    {
        Token t = advance();
        p->intStart = static_cast<KrustI128>(t.byteValue);
        p->range = t.range;
        if (check(TokenKind::DotDot) || check(TokenKind::DotDotEq))
        {
            p->isInclusive = (advance().kind == TokenKind::DotDotEq);
            p->kind = PatternKind::ByteRange;
            if (!check(TokenKind::ByteLit))
            {
                diags_.error(DiagID::InvalidPattern, cur().range, "expected byte literal end of range pattern");
            }
            else
            {
                Token et = advance();
                p->intEnd = static_cast<KrustI128>(et.byteValue);
                p->range.end = et.range.end;
            }
        }
        else
        {
            p->kind = PatternKind::Byte;
        }
        return p;
    }
    if (check(TokenKind::Minus) || check(TokenKind::IntLit))
    {
        auto parseSignedInt = [&]() -> KrustI128 {
            bool neg = match(TokenKind::Minus);
            if (!check(TokenKind::IntLit))
            {
                diags_.error(DiagID::InvalidPattern, cur().range, "expected integer literal in pattern");
                return 0;
            }
            Token t = advance();
            p->range.end = t.range.end;
            KrustI128 v = static_cast<KrustI128>(t.intValue);
            return neg ? -v : v;
        };
        p->intStart = parseSignedInt();
        if (check(TokenKind::DotDot) || check(TokenKind::DotDotEq))
        {
            p->isInclusive = (advance().kind == TokenKind::DotDotEq);
            p->kind = PatternKind::IntRange;
            p->intEnd = parseSignedInt();
        }
        else
        {
            p->kind = PatternKind::Int;
        }
        return p;
    }
    if (check(TokenKind::Ident) && peek(1).kind == TokenKind::ColonColon && peek(2).kind == TokenKind::Ident)
    {
        Token eTok = advance();
        advance(); // ::
        Token vTok = advance();
        p->kind = PatternKind::EnumPath;
        p->enumName = std::string(eTok.spelling);
        p->variantName = std::string(vTok.spelling);
        p->range = {eTok.range.begin, vTok.range.end};
        return p;
    }

    diags_.error(DiagID::InvalidPattern, cur().range, "invalid match pattern");
    advance();
    return p;
}

Expr *Parser::parseMatchExpr()
{
    auto *e = ctx_.create<Expr>();
    e->kind = ExprKind::Match;
    e->range.begin = cur().range.begin;
    expect(TokenKind::KwMatch);
    e->scrutinee = parseExpr(false);
    expect(TokenKind::LBrace, "'{'");

    while (!check(TokenKind::RBrace) && !atEnd())
    {
        MatchArm arm;
        arm.range.begin = cur().range.begin;
        arm.pattern = parsePattern();
        expect(TokenKind::FatArrow, "'=>'");
        arm.body = parseExpr(true);
        arm.range.end = arm.body ? arm.body->range.end : cur().range.end;
        e->arms.push_back(arm);
        if (!match(TokenKind::Comma))
        {
            if (!isBlockLikeExpr(arm.body) && !check(TokenKind::RBrace))
            {
                expect(TokenKind::Comma, "',' or '}'");
            }
        }
    }
    e->range.end = cur().range.end;
    expect(TokenKind::RBrace, "'}'");
    return e;
}

Expr *Parser::parseArrayExpr()
{
    SourceLocation begin = advance().range.begin; // '['
    auto *e = ctx_.create<Expr>();
    e->range.begin = begin;

    if (check(TokenKind::RBracket))
    {
        e->kind = ExprKind::ArrayInit;
        e->range.end = advance().range.end;
        return e;
    }

    Expr *first = parseExpr(true);
    if (match(TokenKind::Semi))
    {
        e->kind = ExprKind::ArrayRepeat;
        e->lhs = first;
        e->repeatCount = parseExpr(true);
        e->range.end = cur().range.end;
        expect(TokenKind::RBracket, "']'");
        return e;
    }

    e->kind = ExprKind::ArrayInit;
    if (first)
        e->elements.push_back(first);
    while (match(TokenKind::Comma))
    {
        if (check(TokenKind::RBracket))
            break;
        Expr *el = parseExpr(true);
        if (el)
            e->elements.push_back(el);
    }
    e->range.end = cur().range.end;
    expect(TokenKind::RBracket, "']'");
    return e;
}

Expr *Parser::parseSizeOrAlignOf(ExprKind kind)
{
    auto *e = ctx_.create<Expr>();
    e->kind = kind;
    e->range.begin = advance().range.begin; // sizeof / alignof
    expect(TokenKind::LParen, "'('");

    // Definitely a type if it starts with pointer/array/fn/extern/void/va_list/Self or ()
    bool definiteType =
        cur().isAny(TokenKind::Star, TokenKind::KwConst, TokenKind::LBracket, TokenKind::KwFn, TokenKind::KwExtern,
                    TokenKind::KwVoid, TokenKind::KwVaList, TokenKind::KwSelfType) ||
        (check(TokenKind::LParen) && peek(1).kind == TokenKind::RParen);

    if (definiteType)
    {
        e->queryIsType = true;
        e->queryType = parseType();
    }
    else if (check(TokenKind::Ident) && peek(1).kind == TokenKind::RParen)
    {
        // Ambiguous single identifier (e.g. sizeof(Timespec) vs sizeof(storage)):
        // Save both representations so Sema resolves against Type vs Value namespaces.
        Token idTok = cur();
        e->queryType = parseType();
        auto *pe = ctx_.create<Expr>();
        pe->kind = ExprKind::Path;
        pe->range = idTok.range;
        PathSegment seg;
        seg.name = std::string(idTok.spelling);
        seg.range = idTok.range;
        pe->path.push_back(std::move(seg));
        e->queryExpr = pe;
        e->queryIsType = false;
    }
    else if (check(TokenKind::Ident) && peek(1).kind == TokenKind::Lt)
    {
        // Probe ahead: only parse as generic type if a matching closing '>' precedes ')'
        int depth = 0;
        size_t scan = pos_ + 1;
        bool looksLikeGenericType = false;
        while (scan < tokens_.size())
        {
            TokenKind sk = tokens_[scan].kind;
            if (sk == TokenKind::Lt)
                ++depth;
            else if (sk == TokenKind::Gt)
            {
                --depth;
                if (depth == 0)
                {
                    looksLikeGenericType = (scan + 1 < tokens_.size() && tokens_[scan + 1].kind == TokenKind::RParen);
                    break;
                }
            }
            else if (sk == TokenKind::Shr)
            {
                depth -= 2;
                if (depth <= 0)
                {
                    looksLikeGenericType = (scan + 1 < tokens_.size() && tokens_[scan + 1].kind == TokenKind::RParen);
                    break;
                }
            }
            else if (sk == TokenKind::Semi || sk == TokenKind::LBrace || sk == TokenKind::Eof)
            {
                break;
            }
            ++scan;
        }
        if (looksLikeGenericType)
        {
            e->queryIsType = true;
            e->queryType = parseType();
        }
        else
        {
            e->queryIsType = false;
            e->queryExpr = parseExpr(true);
        }
    }
    else
    {
        e->queryIsType = false;
        e->queryExpr = parseExpr(true);
    }

    e->range.end = cur().range.end;
    expect(TokenKind::RParen, "')'");
    return e;
}

Expr *Parser::parseOffsetOf()
{
    auto *e = ctx_.create<Expr>();
    e->kind = ExprKind::OffsetOf;
    e->range.begin = advance().range.begin; // offsetof
    expect(TokenKind::LParen, "'('");
    e->queryType = parseType();
    expect(TokenKind::Comma, "','");
    if (!check(TokenKind::Ident))
    {
        diags_.error(DiagID::ExpectedIdent, cur().range, "expected field name in offsetof");
    }
    else
    {
        Token ft = advance();
        e->offsetofField = std::string(ft.spelling);
        e->memberRange = ft.range;
    }
    e->range.end = cur().range.end;
    expect(TokenKind::RParen, "')'");
    return e;
}

Expr *Parser::parseVaIntrinsic(ExprKind kind)
{
    auto *e = ctx_.create<Expr>();
    e->kind = kind;
    e->range.begin = advance().range.begin;
    if (kind == ExprKind::VaArg)
    {
        if (check(TokenKind::ColonColon) && peek(1).kind == TokenKind::Lt)
        {
            e->genericArgs = parseTurbofish();
        }
        else
        {
            diags_.error(DiagID::InvalidVaIntrinsic, cur().range,
                         "va_arg requires explicit type turbofish: va_arg::<T>(&ap)");
        }
    }
    expect(TokenKind::LParen, "'('");
    e->lhs = parseExpr(true);
    if (kind == ExprKind::VaStart || kind == ExprKind::VaCopy)
    {
        expect(TokenKind::Comma, "','");
        e->rhs = parseExpr(true);
    }
    e->range.end = cur().range.end;
    expect(TokenKind::RParen, "')'");
    return e;
}

} // namespace krust
