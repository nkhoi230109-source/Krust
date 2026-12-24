#pragma once

#include <string_view>

namespace krust {

enum class TokenKind {
    // Special
    Eof,
    Invalid,

    // Identifiers & Literals
    Ident,
    IntLit,
    FloatLit,
    ByteLit,
    StringLit,
    CStringLit,

    // Keywords
    KwAs,
    KwBreak,
    KwConst,
    KwContinue,
    KwElse,
    KwEnum,
    KwExtern,
    KwFalse,
    KwFn,
    KwIf,
    KwImpl,
    KwImport,
    KwLet,
    KwLoop,
    KwMatch,
    KwNull,
    KwOffsetof,
    KwReturn,
    KwSelf,     // self
    KwSelfType, // Self
    KwSizeof,
    KwAlignof,
    KwStatic,
    KwStruct,
    KwTrue,
    KwType,
    KwUnion,
    KwVaArg,
    KwVaCopy,
    KwVaEnd,
    KwVaList,
    KwVaStart,
    KwWhile,
    KwVoid,

    // Punctuators & Operators
    LParen,     // (
    RParen,     // )
    LBrace,     // {
    RBrace,     // }
    LBracket,   // [
    RBracket,   // ]
    Comma,      // ,
    Semi,       // ;
    Colon,      // :
    ColonColon, // ::
    Dot,        // .
    DotDot,     // ..
    DotDotEq,   // ..=
    Ellipsis,   // ...
    Arrow,      // ->
    FatArrow,   // =>
    HashLBrack, // #[

    Plus,       // +
    Minus,      // -
    Star,       // *
    Slash,      // /
    Percent,    // %
    Amp,        // &
    AmpAmp,     // &&
    Pipe,       // |
    PipePipe,   // ||
    Caret,      // ^
    Bang,       // !
    Eq,         // =
    EqEq,       // ==
    BangEq,     // !=
    Lt,         // <
    LtEq,       // <=
    Gt,         // >
    GtEq,       // >=
    Shl,        // <<
    Shr,        // >>

    PlusEq,     // +=
    MinusEq,    // -=
    StarEq,     // *=
    SlashEq,    // /=
    PercentEq,  // %=
    AmpEq,      // &=
    PipeEq,     // |=
    CaretEq,    // ^=
    ShlEq,      // <<=
    ShrEq,      // >>=
};

std::string_view tokenKindName(TokenKind kind);
TokenKind lookupKeyword(std::string_view text);
bool isAssignOp(TokenKind kind);

} // namespace krust
