#pragma once

#include "krust/Basic/SourceLocation.h"
#include "krust/Basic/TokenKinds.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace krust {

struct Token {
    TokenKind kind = TokenKind::Invalid;
    SourceRange range;
    std::string_view spelling; // slice into SourceManager buffer

    // Decoded literal payloads (populated by Lexer for literal tokens)
    std::string decodedString; // for StringLit / CStringLit (without trailing NUL)
    std::string numSuffix;     // e.g. "i32", "usize", "f64"
    __uint128_t intValue = 0;
    double floatValue = 0.0;
    uint8_t byteValue = 0;

    bool is(TokenKind k) const { return kind == k; }
    bool isNot(TokenKind k) const { return kind != k; }
    bool isAny(TokenKind k) const { return kind == k; }
    template <typename... Ks>
    bool isAny(TokenKind first, Ks... rest) const {
        return kind == first || isAny(rest...);
    }

    SourceLocation loc() const { return range.begin; }
};

} // namespace krust
