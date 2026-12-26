#include "krust/Basic/Diagnostic.h"
#include "krust/Basic/SourceManager.h"
#include "krust/Lex/Lexer.h"
#include "test_harness.h"

using namespace krust;

static std::vector<Token> lexCode(const std::string &code, StoredDiagnosticConsumer **outConsumer = nullptr)
{
    static SourceManager sm;
    auto fid = sm.addMemoryBuffer("test.kr", code);
    auto consumer = std::make_unique<StoredDiagnosticConsumer>();
    if (outConsumer)
        *outConsumer = consumer.get();
    DiagnosticsEngine diags(sm, std::move(consumer));
    Lexer lex(fid, sm, diags);
    return lex.lexAll();
}

KTEST(lexer_keywords_and_punctuators)
{
    auto toks = lexCode("fn main() -> i32 { let x = 0; x += 1; a->b; Foo::<u8>::bar; #[repr(C)] ... ..= }");
    KASSERT(toks.size() > 20);
    KASSERT(toks[0].is(TokenKind::KwFn));
    KASSERT(toks[1].is(TokenKind::Ident) && toks[1].spelling == "main");
    KASSERT(toks[4].is(TokenKind::Arrow));
    bool foundPlusEq = false, foundColonColon = false, foundHashLBrack = false;
    bool foundEllipsis = false, foundDotDotEq = false;
    for (const auto &t : toks)
    {
        if (t.is(TokenKind::PlusEq))
            foundPlusEq = true;
        if (t.is(TokenKind::ColonColon))
            foundColonColon = true;
        if (t.is(TokenKind::HashLBrack))
            foundHashLBrack = true;
        if (t.is(TokenKind::Ellipsis))
            foundEllipsis = true;
        if (t.is(TokenKind::DotDotEq))
            foundDotDotEq = true;
    }
    KASSERT(foundPlusEq && foundColonColon && foundHashLBrack && foundEllipsis && foundDotDotEq);
}

KTEST(lexer_numbers_bases_and_suffixes)
{
    auto toks = lexCode("42 1_000_000 0xFF 0o755 0b1010 7u64 3.14f32 1e-3");
    KASSERT_EQ(static_cast<uint64_t>(toks[0].intValue), 42ULL);
    KASSERT_EQ(static_cast<uint64_t>(toks[1].intValue), 1000000ULL);
    KASSERT_EQ(static_cast<uint64_t>(toks[2].intValue), 255ULL);
    KASSERT_EQ(static_cast<uint64_t>(toks[3].intValue), 0755ULL);
    KASSERT_EQ(static_cast<uint64_t>(toks[4].intValue), 10ULL);
    KASSERT_EQ(static_cast<uint64_t>(toks[5].intValue), 7ULL);
    KASSERT_EQ(toks[5].numSuffix, std::string("u64"));
    KASSERT(toks[6].is(TokenKind::FloatLit) && toks[6].numSuffix == "f32");
    KASSERT(toks[7].is(TokenKind::FloatLit));
}

KTEST(lexer_cstrings_bytes_and_escapes)
{
    auto toks = lexCode("c\"hello\\n\\x41\\0world\" b'\\n' b'Z'");
    KASSERT(toks[0].is(TokenKind::CStringLit));
    KASSERT_EQ(toks[0].decodedString.size(), 13ULL);
    KASSERT_EQ(toks[0].decodedString[5], '\n');
    KASSERT_EQ(toks[0].decodedString[6], 'A');
    KASSERT_EQ(toks[0].decodedString[7], '\0');
    KASSERT(toks[1].is(TokenKind::ByteLit) && toks[1].byteValue == '\n');
    KASSERT(toks[2].is(TokenKind::ByteLit) && toks[2].byteValue == 'Z');
}

KTEST(lexer_nested_comments)
{
    auto toks = lexCode("a /* outer /* inner */ still comment */ b // line comment\nc");
    KASSERT_EQ(toks.size(), 4ULL); // a, b, c, eof
    KASSERT_EQ(toks[0].spelling, std::string_view("a"));
    KASSERT_EQ(toks[1].spelling, std::string_view("b"));
    KASSERT_EQ(toks[2].spelling, std::string_view("c"));
}

KTEST(lexer_error_unterminated_string)
{
    SourceManager sm;
    auto fid = sm.addMemoryBuffer("err.kr", "let s = c\"unterminated");
    auto consumer = std::make_unique<StoredDiagnosticConsumer>();
    auto *raw = consumer.get();
    DiagnosticsEngine diags(sm, std::move(consumer));
    Lexer lex(fid, sm, diags);
    lex.lexAll();
    KASSERT(diags.hasErrors());
    KASSERT(!raw->diagnostics().empty());
    KASSERT(raw->diagnostics()[0].id == DiagID::UnterminatedString);
}

void registerLexerTests()
{}
