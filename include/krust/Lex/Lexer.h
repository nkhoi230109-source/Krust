#pragma once

#include "krust/Basic/Diagnostic.h"
#include "krust/Basic/SourceManager.h"
#include "krust/Lex/Token.h"

#include <vector>

namespace krust {

class Lexer {
public:
    Lexer(FileID fileID, const SourceManager &sm, DiagnosticsEngine &diags);

    Token nextToken();
    std::vector<Token> lexAll();

    FileID fileID() const { return fileID_; }

private:
    void skipWhitespaceAndComments();
    char peek(size_t ahead = 0) const;
    char advance();
    bool atEnd() const { return pos_ >= buf_.size(); }

    SourceLocation curLoc() const { return {fileID_, static_cast<uint32_t>(pos_)}; }
    SourceRange makeRange(uint32_t start, uint32_t end) const {
        return {{fileID_, start}, {fileID_, end}};
    }

    Token lexIdentifierOrKeyword(uint32_t start);
    Token lexRawIdentifier(uint32_t start);
    Token lexNumber(uint32_t start);
    Token lexString(uint32_t start, bool isCString);
    Token lexByteLiteral(uint32_t start);
    bool lexEscapeSequence(char &outByte, uint32_t escStart);
    Token lexPunctuator(uint32_t start);

    FileID fileID_;
    std::string_view buf_;
    DiagnosticsEngine &diags_;
    size_t pos_ = 0;
};

} // namespace krust
