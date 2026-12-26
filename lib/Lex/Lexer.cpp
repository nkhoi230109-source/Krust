#include "krust/Lex/Lexer.h"

#include <cctype>
#include <cstdlib>

namespace krust
{

std::string_view tokenKindName(TokenKind kind)
{
    switch (kind)
    {
    case TokenKind::Eof:
        return "eof";
    case TokenKind::Invalid:
        return "invalid";
    case TokenKind::Ident:
        return "identifier";
    case TokenKind::IntLit:
        return "integer literal";
    case TokenKind::FloatLit:
        return "float literal";
    case TokenKind::ByteLit:
        return "byte literal";
    case TokenKind::StringLit:
        return "string literal";
    case TokenKind::CStringLit:
        return "c-string literal";
    case TokenKind::KwAs:
        return "as";
    case TokenKind::KwBreak:
        return "break";
    case TokenKind::KwConst:
        return "const";
    case TokenKind::KwContinue:
        return "continue";
    case TokenKind::KwElse:
        return "else";
    case TokenKind::KwEnum:
        return "enum";
    case TokenKind::KwExtern:
        return "extern";
    case TokenKind::KwFalse:
        return "false";
    case TokenKind::KwFn:
        return "fn";
    case TokenKind::KwIf:
        return "if";
    case TokenKind::KwImpl:
        return "impl";
    case TokenKind::KwImport:
        return "import";
    case TokenKind::KwLet:
        return "let";
    case TokenKind::KwLoop:
        return "loop";
    case TokenKind::KwMatch:
        return "match";
    case TokenKind::KwNull:
        return "null";
    case TokenKind::KwOffsetof:
        return "offsetof";
    case TokenKind::KwReturn:
        return "return";
    case TokenKind::KwSelf:
        return "self";
    case TokenKind::KwSelfType:
        return "Self";
    case TokenKind::KwSizeof:
        return "sizeof";
    case TokenKind::KwAlignof:
        return "alignof";
    case TokenKind::KwStatic:
        return "static";
    case TokenKind::KwStruct:
        return "struct";
    case TokenKind::KwTrue:
        return "true";
    case TokenKind::KwType:
        return "type";
    case TokenKind::KwUnion:
        return "union";
    case TokenKind::KwVaArg:
        return "va_arg";
    case TokenKind::KwVaCopy:
        return "va_copy";
    case TokenKind::KwVaEnd:
        return "va_end";
    case TokenKind::KwVaList:
        return "va_list";
    case TokenKind::KwVaStart:
        return "va_start";
    case TokenKind::KwWhile:
        return "while";
    case TokenKind::KwVoid:
        return "void";
    case TokenKind::LParen:
        return "(";
    case TokenKind::RParen:
        return ")";
    case TokenKind::LBrace:
        return "{";
    case TokenKind::RBrace:
        return "}";
    case TokenKind::LBracket:
        return "[";
    case TokenKind::RBracket:
        return "]";
    case TokenKind::Comma:
        return ",";
    case TokenKind::Semi:
        return ";";
    case TokenKind::Colon:
        return ":";
    case TokenKind::ColonColon:
        return "::";
    case TokenKind::Dot:
        return ".";
    case TokenKind::DotDot:
        return "..";
    case TokenKind::DotDotEq:
        return "..=";
    case TokenKind::Ellipsis:
        return "...";
    case TokenKind::Arrow:
        return "->";
    case TokenKind::FatArrow:
        return "=>";
    case TokenKind::HashLBrack:
        return "#[";
    case TokenKind::Plus:
        return "+";
    case TokenKind::Minus:
        return "-";
    case TokenKind::Star:
        return "*";
    case TokenKind::Slash:
        return "/";
    case TokenKind::Percent:
        return "%";
    case TokenKind::Amp:
        return "&";
    case TokenKind::AmpAmp:
        return "&&";
    case TokenKind::Pipe:
        return "|";
    case TokenKind::PipePipe:
        return "||";
    case TokenKind::Caret:
        return "^";
    case TokenKind::Bang:
        return "!";
    case TokenKind::Eq:
        return "=";
    case TokenKind::EqEq:
        return "==";
    case TokenKind::BangEq:
        return "!=";
    case TokenKind::Lt:
        return "<";
    case TokenKind::LtEq:
        return "<=";
    case TokenKind::Gt:
        return ">";
    case TokenKind::GtEq:
        return ">=";
    case TokenKind::Shl:
        return "<<";
    case TokenKind::Shr:
        return ">>";
    case TokenKind::PlusEq:
        return "+=";
    case TokenKind::MinusEq:
        return "-=";
    case TokenKind::StarEq:
        return "*=";
    case TokenKind::SlashEq:
        return "/=";
    case TokenKind::PercentEq:
        return "%=";
    case TokenKind::AmpEq:
        return "&=";
    case TokenKind::PipeEq:
        return "|=";
    case TokenKind::CaretEq:
        return "^=";
    case TokenKind::ShlEq:
        return "<<=";
    case TokenKind::ShrEq:
        return ">>=";
    }
    return "<unknown>";
}

TokenKind lookupKeyword(std::string_view text)
{
    switch (text.size())
    {
    case 2:
        if (text == "as")
            return TokenKind::KwAs;
        if (text == "fn")
            return TokenKind::KwFn;
        if (text == "if")
            return TokenKind::KwIf;
        break;
    case 3:
        if (text == "let")
            return TokenKind::KwLet;
        break;
    case 4:
        if (text == "else")
            return TokenKind::KwElse;
        if (text == "enum")
            return TokenKind::KwEnum;
        if (text == "impl")
            return TokenKind::KwImpl;
        if (text == "loop")
            return TokenKind::KwLoop;
        if (text == "null")
            return TokenKind::KwNull;
        if (text == "self")
            return TokenKind::KwSelf;
        if (text == "Self")
            return TokenKind::KwSelfType;
        if (text == "true")
            return TokenKind::KwTrue;
        if (text == "type")
            return TokenKind::KwType;
        if (text == "void")
            return TokenKind::KwVoid;
        break;
    case 5:
        if (text == "break")
            return TokenKind::KwBreak;
        if (text == "const")
            return TokenKind::KwConst;
        if (text == "false")
            return TokenKind::KwFalse;
        if (text == "match")
            return TokenKind::KwMatch;
        if (text == "union")
            return TokenKind::KwUnion;
        if (text == "while")
            return TokenKind::KwWhile;
        break;
    case 6:
        if (text == "extern")
            return TokenKind::KwExtern;
        if (text == "import")
            return TokenKind::KwImport;
        if (text == "return")
            return TokenKind::KwReturn;
        if (text == "sizeof")
            return TokenKind::KwSizeof;
        if (text == "static")
            return TokenKind::KwStatic;
        if (text == "struct")
            return TokenKind::KwStruct;
        if (text == "va_arg")
            return TokenKind::KwVaArg;
        if (text == "va_end")
            return TokenKind::KwVaEnd;
        break;
    case 7:
        if (text == "alignof")
            return TokenKind::KwAlignof;
        if (text == "va_copy")
            return TokenKind::KwVaCopy;
        if (text == "va_list")
            return TokenKind::KwVaList;
        break;
    case 8:
        if (text == "continue")
            return TokenKind::KwContinue;
        if (text == "offsetof")
            return TokenKind::KwOffsetof;
        if (text == "va_start")
            return TokenKind::KwVaStart;
        break;
    default:
        break;
    }
    return TokenKind::Ident;
}

bool isAssignOp(TokenKind kind)
{
    switch (kind)
    {
    case TokenKind::Eq:
    case TokenKind::PlusEq:
    case TokenKind::MinusEq:
    case TokenKind::StarEq:
    case TokenKind::SlashEq:
    case TokenKind::PercentEq:
    case TokenKind::AmpEq:
    case TokenKind::PipeEq:
    case TokenKind::CaretEq:
    case TokenKind::ShlEq:
    case TokenKind::ShrEq:
        return true;
    default:
        return false;
    }
}

namespace
{

bool isIdentStart(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool isIdentCont(char c)
{
    return isIdentStart(c) || (c >= '0' && c <= '9');
}

int hexVal(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
        return 10 + (c - 'A');
    return -1;
}

} // namespace

Lexer::Lexer(FileID fileID, const SourceManager &sm, DiagnosticsEngine &diags)
    : fileID_(fileID), buf_(sm.getBuffer(fileID)), diags_(diags)
{}

char Lexer::peek(size_t ahead) const
{
    if (pos_ + ahead >= buf_.size())
        return '\0';
    return buf_[pos_ + ahead];
}

char Lexer::advance()
{
    if (atEnd())
        return '\0';
    return buf_[pos_++];
}

void Lexer::skipWhitespaceAndComments()
{
    while (!atEnd())
    {
        char c = peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
        {
            advance();
            continue;
        }
        if (c == '/' && peek(1) == '/')
        {
            advance();
            advance();
            while (!atEnd() && peek() != '\n')
                advance();
            continue;
        }
        if (c == '/' && peek(1) == '*')
        {
            uint32_t start = static_cast<uint32_t>(pos_);
            advance();
            advance();
            int depth = 1;
            while (!atEnd() && depth > 0)
            {
                if (peek() == '/' && peek(1) == '*')
                {
                    advance();
                    advance();
                    ++depth;
                }
                else if (peek() == '*' && peek(1) == '/')
                {
                    advance();
                    advance();
                    --depth;
                }
                else
                {
                    advance();
                }
            }
            if (depth > 0)
            {
                diags_.error(DiagID::UnterminatedComment, makeRange(start, static_cast<uint32_t>(pos_)),
                             "unterminated block comment");
            }
            continue;
        }
        break;
    }
}

bool Lexer::lexEscapeSequence(char &outByte, uint32_t escStart)
{
    if (atEnd())
    {
        diags_.error(DiagID::InvalidEscape, makeRange(escStart, static_cast<uint32_t>(pos_)),
                     "unterminated escape sequence");
        return false;
    }
    char c = advance();
    switch (c)
    {
    case 'n':
        outByte = '\n';
        return true;
    case 'r':
        outByte = '\r';
        return true;
    case 't':
        outByte = '\t';
        return true;
    case '\\':
        outByte = '\\';
        return true;
    case '"':
        outByte = '"';
        return true;
    case '\'':
        outByte = '\'';
        return true;
    case '0':
        outByte = '\0';
        return true;
    case 'x': {
        int hi = hexVal(peek(0));
        int lo = hexVal(peek(1));
        if (hi < 0 || lo < 0)
        {
            diags_.error(DiagID::InvalidEscape, makeRange(escStart, static_cast<uint32_t>(pos_)),
                         "invalid hex escape sequence; expected two hex digits");
            return false;
        }
        advance();
        advance();
        outByte = static_cast<char>((hi << 4) | lo);
        return true;
    }
    default:
        diags_.error(DiagID::InvalidEscape, makeRange(escStart, static_cast<uint32_t>(pos_)),
                     std::string("unknown escape sequence '\\") + c + "'");
        return false;
    }
}

Token Lexer::lexString(uint32_t start, bool isCString)
{
    // Opening quote has already been consumed
    Token tok;
    tok.kind = isCString ? TokenKind::CStringLit : TokenKind::StringLit;
    while (!atEnd() && peek() != '"')
    {
        if (peek() == '\\')
        {
            uint32_t escStart = static_cast<uint32_t>(pos_);
            advance();
            char ch = 0;
            if (lexEscapeSequence(ch, escStart))
            {
                tok.decodedString.push_back(ch);
            }
        }
        else
        {
            tok.decodedString.push_back(advance());
        }
    }
    if (atEnd())
    {
        diags_.error(DiagID::UnterminatedString, makeRange(start, static_cast<uint32_t>(pos_)),
                     isCString ? "unterminated C string literal" : "unterminated string literal");
    }
    else
    {
        advance(); // closing quote
    }
    tok.range = makeRange(start, static_cast<uint32_t>(pos_));
    tok.spelling = buf_.substr(start, pos_ - start);
    return tok;
}

Token Lexer::lexByteLiteral(uint32_t start)
{
    // b' already consumed
    Token tok;
    tok.kind = TokenKind::ByteLit;
    std::string bytes;
    while (!atEnd() && peek() != '\'' && peek() != '\n')
    {
        if (peek() == '\\')
        {
            uint32_t escStart = static_cast<uint32_t>(pos_);
            advance();
            char ch = 0;
            if (lexEscapeSequence(ch, escStart))
            {
                bytes.push_back(ch);
            }
        }
        else
        {
            bytes.push_back(advance());
        }
    }
    if (atEnd() || peek() != '\'')
    {
        diags_.error(DiagID::UnterminatedByteLit, makeRange(start, static_cast<uint32_t>(pos_)),
                     "unterminated byte literal");
    }
    else
    {
        advance(); // closing '
    }
    if (bytes.empty())
    {
        diags_.error(DiagID::EmptyByteLiteral, makeRange(start, static_cast<uint32_t>(pos_)), "empty byte literal");
    }
    else if (bytes.size() > 1)
    {
        diags_.error(DiagID::MultiByteLiteral, makeRange(start, static_cast<uint32_t>(pos_)),
                     "byte literal must contain exactly one byte");
    }
    else
    {
        tok.byteValue = static_cast<uint8_t>(bytes[0]);
    }
    tok.range = makeRange(start, static_cast<uint32_t>(pos_));
    tok.spelling = buf_.substr(start, pos_ - start);
    return tok;
}

Token Lexer::lexIdentifierOrKeyword(uint32_t start)
{
    while (!atEnd() && isIdentCont(peek()))
        advance();
    Token tok;
    tok.range = makeRange(start, static_cast<uint32_t>(pos_));
    tok.spelling = buf_.substr(start, pos_ - start);
    tok.kind = lookupKeyword(tok.spelling);
    return tok;
}

Token Lexer::lexRawIdentifier(uint32_t start)
{
    uint32_t identStart = static_cast<uint32_t>(pos_);
    while (!atEnd() && isIdentCont(peek()))
        advance();
    Token tok;
    tok.kind = TokenKind::Ident;
    tok.range = makeRange(start, static_cast<uint32_t>(pos_));
    tok.spelling = buf_.substr(identStart, pos_ - identStart);
    return tok;
}

Token Lexer::lexNumber(uint32_t start)
{
    Token tok;
    bool isFloat = false;
    int base = 10;
    std::string digits;

    if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X'))
    {
        base = 16;
        advance();
        advance();
        while (!atEnd() && (hexVal(peek()) >= 0 || peek() == '_'))
        {
            char c = advance();
            if (c != '_')
                digits.push_back(c);
        }
        if (digits.empty())
        {
            diags_.error(DiagID::InvalidNumberLiteral, makeRange(start, static_cast<uint32_t>(pos_)),
                         "expected hex digits after '0x'");
            tok.kind = TokenKind::Invalid;
            tok.range = makeRange(start, static_cast<uint32_t>(pos_));
            tok.spelling = buf_.substr(start, pos_ - start);
            return tok;
        }
    }
    else if (peek() == '0' && (peek(1) == 'o' || peek(1) == 'O'))
    {
        base = 8;
        advance();
        advance();
        while (!atEnd() && ((peek() >= '0' && peek() <= '7') || peek() == '_'))
        {
            char c = advance();
            if (c != '_')
                digits.push_back(c);
        }
        if (digits.empty())
        {
            diags_.error(DiagID::InvalidNumberLiteral, makeRange(start, static_cast<uint32_t>(pos_)),
                         "expected octal digits after '0o'");
            tok.kind = TokenKind::Invalid;
            tok.range = makeRange(start, static_cast<uint32_t>(pos_));
            tok.spelling = buf_.substr(start, pos_ - start);
            return tok;
        }
    }
    else if (peek() == '0' && (peek(1) == 'b' || peek(1) == 'B'))
    {
        base = 2;
        advance();
        advance();
        while (!atEnd() && (peek() == '0' || peek() == '1' || peek() == '_'))
        {
            char c = advance();
            if (c != '_')
                digits.push_back(c);
        }
        if (digits.empty())
        {
            diags_.error(DiagID::InvalidNumberLiteral, makeRange(start, static_cast<uint32_t>(pos_)),
                         "expected binary digits after '0b'");
            tok.kind = TokenKind::Invalid;
            tok.range = makeRange(start, static_cast<uint32_t>(pos_));
            tok.spelling = buf_.substr(start, pos_ - start);
            return tok;
        }
    }
    else
    {
        while (!atEnd() && ((peek() >= '0' && peek() <= '9') || peek() == '_'))
        {
            char c = advance();
            if (c != '_')
                digits.push_back(c);
        }
        // Fractional part only if '.' is followed by a digit (avoids eating '..' range or '.method')
        if (peek() == '.' && (peek(1) >= '0' && peek(1) <= '9'))
        {
            isFloat = true;
            digits.push_back(advance());
            while (!atEnd() && ((peek() >= '0' && peek() <= '9') || peek() == '_'))
            {
                char c = advance();
                if (c != '_')
                    digits.push_back(c);
            }
        }
        // Exponent
        if (peek() == 'e' || peek() == 'E')
        {
            isFloat = true;
            digits.push_back(advance());
            if (peek() == '+' || peek() == '-')
                digits.push_back(advance());
            size_t expCount = 0;
            while (!atEnd() && ((peek() >= '0' && peek() <= '9') || peek() == '_'))
            {
                char c = advance();
                if (c != '_')
                {
                    digits.push_back(c);
                    ++expCount;
                }
            }
            if (expCount == 0)
            {
                diags_.error(DiagID::InvalidNumberLiteral, makeRange(start, static_cast<uint32_t>(pos_)),
                             "expected digits in floating-point exponent");
            }
        }
    }

    // Optional type suffix
    std::string suffix;
    if (isIdentStart(peek()))
    {
        while (!atEnd() && isIdentCont(peek()))
        {
            suffix.push_back(advance());
        }
    }
    tok.numSuffix = suffix;

    if (!suffix.empty())
    {
        bool validFloat = (suffix == "f32" || suffix == "f64");
        bool validInt = (suffix == "i8" || suffix == "i16" || suffix == "i32" || suffix == "i64" || suffix == "i128" ||
                         suffix == "isize" || suffix == "u8" || suffix == "u16" || suffix == "u32" || suffix == "u64" ||
                         suffix == "u128" || suffix == "usize");
        if (validFloat && base == 10)
        {
            isFloat = true;
        }
        else if (!validInt || isFloat)
        {
            diags_.error(DiagID::InvalidNumberLiteral, makeRange(start, static_cast<uint32_t>(pos_)),
                         "invalid numeric literal suffix '" + suffix + "'");
        }
    }

    tok.range = makeRange(start, static_cast<uint32_t>(pos_));
    tok.spelling = buf_.substr(start, pos_ - start);

    if (isFloat)
    {
        tok.kind = TokenKind::FloatLit;
        tok.floatValue = std::strtod(digits.c_str(), nullptr);
    }
    else
    {
        tok.kind = TokenKind::IntLit;
        __uint128_t val = 0;
        bool overflow = false;
        __uint128_t maxVal = ~static_cast<__uint128_t>(0);
        for (char c : digits)
        {
            int d = hexVal(c);
            if (d < 0 || d >= base)
                continue;
            if (val > (maxVal - static_cast<unsigned>(d)) / static_cast<unsigned>(base))
            {
                overflow = true;
                break;
            }
            val = val * static_cast<unsigned>(base) + static_cast<unsigned>(d);
        }
        if (overflow)
        {
            diags_.error(DiagID::InvalidNumberLiteral, tok.range, "integer literal overflows 128-bit unsigned range");
        }
        tok.intValue = val;
    }
    return tok;
}

Token Lexer::lexPunctuator(uint32_t start)
{
    char c = advance();
    TokenKind kind = TokenKind::Invalid;

    switch (c)
    {
    case '(':
        kind = TokenKind::LParen;
        break;
    case ')':
        kind = TokenKind::RParen;
        break;
    case '{':
        kind = TokenKind::LBrace;
        break;
    case '}':
        kind = TokenKind::RBrace;
        break;
    case '[':
        kind = TokenKind::LBracket;
        break;
    case ']':
        kind = TokenKind::RBracket;
        break;
    case ',':
        kind = TokenKind::Comma;
        break;
    case ';':
        kind = TokenKind::Semi;
        break;
    case ':':
        if (peek() == ':')
        {
            advance();
            kind = TokenKind::ColonColon;
        }
        else
            kind = TokenKind::Colon;
        break;
    case '.':
        if (peek() == '.' && peek(1) == '.')
        {
            advance();
            advance();
            kind = TokenKind::Ellipsis;
        }
        else if (peek() == '.' && peek(1) == '=')
        {
            advance();
            advance();
            kind = TokenKind::DotDotEq;
        }
        else if (peek() == '.')
        {
            advance();
            kind = TokenKind::DotDot;
        }
        else
        {
            kind = TokenKind::Dot;
        }
        break;
    case '#':
        if (peek() == '[')
        {
            advance();
            kind = TokenKind::HashLBrack;
        }
        else
        {
            diags_.error(DiagID::InvalidChar, makeRange(start, static_cast<uint32_t>(pos_)),
                         "unexpected character '#'; attributes use '#[...]'");
            kind = TokenKind::Invalid;
        }
        break;
    case '+':
        if (peek() == '=')
        {
            advance();
            kind = TokenKind::PlusEq;
        }
        else
            kind = TokenKind::Plus;
        break;
    case '-':
        if (peek() == '>')
        {
            advance();
            kind = TokenKind::Arrow;
        }
        else if (peek() == '=')
        {
            advance();
            kind = TokenKind::MinusEq;
        }
        else
            kind = TokenKind::Minus;
        break;
    case '*':
        if (peek() == '=')
        {
            advance();
            kind = TokenKind::StarEq;
        }
        else
            kind = TokenKind::Star;
        break;
    case '/':
        if (peek() == '=')
        {
            advance();
            kind = TokenKind::SlashEq;
        }
        else
            kind = TokenKind::Slash;
        break;
    case '%':
        if (peek() == '=')
        {
            advance();
            kind = TokenKind::PercentEq;
        }
        else
            kind = TokenKind::Percent;
        break;
    case '&':
        if (peek() == '&')
        {
            advance();
            kind = TokenKind::AmpAmp;
        }
        else if (peek() == '=')
        {
            advance();
            kind = TokenKind::AmpEq;
        }
        else
            kind = TokenKind::Amp;
        break;
    case '|':
        if (peek() == '|')
        {
            advance();
            kind = TokenKind::PipePipe;
        }
        else if (peek() == '=')
        {
            advance();
            kind = TokenKind::PipeEq;
        }
        else
            kind = TokenKind::Pipe;
        break;
    case '^':
        if (peek() == '=')
        {
            advance();
            kind = TokenKind::CaretEq;
        }
        else
            kind = TokenKind::Caret;
        break;
    case '!':
        if (peek() == '=')
        {
            advance();
            kind = TokenKind::BangEq;
        }
        else
            kind = TokenKind::Bang;
        break;
    case '=':
        if (peek() == '=')
        {
            advance();
            kind = TokenKind::EqEq;
        }
        else if (peek() == '>')
        {
            advance();
            kind = TokenKind::FatArrow;
        }
        else
            kind = TokenKind::Eq;
        break;
    case '<':
        if (peek() == '<' && peek(1) == '=')
        {
            advance();
            advance();
            kind = TokenKind::ShlEq;
        }
        else if (peek() == '<')
        {
            advance();
            kind = TokenKind::Shl;
        }
        else if (peek() == '=')
        {
            advance();
            kind = TokenKind::LtEq;
        }
        else
        {
            kind = TokenKind::Lt;
        }
        break;
    case '>':
        if (peek() == '>' && peek(1) == '=')
        {
            advance();
            advance();
            kind = TokenKind::ShrEq;
        }
        else if (peek() == '>')
        {
            advance();
            kind = TokenKind::Shr;
        }
        else if (peek() == '=')
        {
            advance();
            kind = TokenKind::GtEq;
        }
        else
        {
            kind = TokenKind::Gt;
        }
        break;
    default:
        diags_.error(DiagID::InvalidChar, makeRange(start, static_cast<uint32_t>(pos_)),
                     std::string("unexpected character '") + c + "'");
        kind = TokenKind::Invalid;
        break;
    }

    Token tok;
    tok.kind = kind;
    tok.range = makeRange(start, static_cast<uint32_t>(pos_));
    tok.spelling = buf_.substr(start, pos_ - start);
    return tok;
}

Token Lexer::nextToken()
{
    skipWhitespaceAndComments();
    uint32_t start = static_cast<uint32_t>(pos_);
    if (atEnd())
    {
        Token eof;
        eof.kind = TokenKind::Eof;
        eof.range = makeRange(start, start);
        return eof;
    }

    char c = peek();
    if (c == 'r' && peek(1) == '#')
    {
        if (isIdentStart(peek(2)))
        {
            advance();
            advance();
            return lexRawIdentifier(start);
        }
        advance();
        advance();
        diags_.error(DiagID::InvalidChar, makeRange(start, static_cast<uint32_t>(pos_)),
                     "expected identifier after 'r#'");
        Token tok;
        tok.kind = TokenKind::Invalid;
        tok.range = makeRange(start, static_cast<uint32_t>(pos_));
        tok.spelling = buf_.substr(start, pos_ - start);
        return tok;
    }
    if (c == 'c' && peek(1) == '"')
    {
        advance();
        advance();
        return lexString(start, true);
    }
    if (c == 'b' && peek(1) == '\'')
    {
        advance();
        advance();
        return lexByteLiteral(start);
    }
    if (c == '"')
    {
        advance();
        return lexString(start, false);
    }
    if (isIdentStart(c))
    {
        return lexIdentifierOrKeyword(start);
    }
    if (c >= '0' && c <= '9')
    {
        return lexNumber(start);
    }
    return lexPunctuator(start);
}

std::vector<Token> Lexer::lexAll()
{
    std::vector<Token> tokens;
    while (true)
    {
        Token tok = nextToken();
        TokenKind k = tok.kind;
        tokens.push_back(std::move(tok));
        if (k == TokenKind::Eof)
            break;
    }
    return tokens;
}

} // namespace krust
