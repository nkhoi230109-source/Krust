#include "krust/Basic/Diagnostic.h"

#include <algorithm>
#include <iomanip>

namespace krust
{

const char *diagCode(DiagID id)
{
    switch (id)
    {
    case DiagID::InvalidChar:
        return "E0001";
    case DiagID::UnterminatedComment:
        return "E0002";
    case DiagID::UnterminatedString:
        return "E0003";
    case DiagID::UnterminatedByteLit:
        return "E0004";
    case DiagID::InvalidEscape:
        return "E0005";
    case DiagID::InvalidNumberLiteral:
        return "E0006";
    case DiagID::EmptyByteLiteral:
        return "E0007";
    case DiagID::MultiByteLiteral:
        return "E0008";

    case DiagID::ExpectedToken:
        return "E0101";
    case DiagID::ExpectedExpr:
        return "E0102";
    case DiagID::ExpectedType:
        return "E0103";
    case DiagID::ExpectedItem:
        return "E0104";
    case DiagID::ExpectedIdent:
        return "E0105";
    case DiagID::InvalidAttribute:
        return "E0106";
    case DiagID::UnexpectedToken:
        return "E0107";
    case DiagID::InvalidReceiver:
        return "E0108";
    case DiagID::InvalidAbi:
        return "E0109";
    case DiagID::InvalidPattern:
        return "E0110";
    case DiagID::ExpectedFieldInit:
        return "E0111";

    case DiagID::FileNotFound:
        return "E0201";
    case DiagID::ImportCycle:
        return "E0202";
    case DiagID::DuplicateDeclaration:
        return "E0203";
    case DiagID::UndefinedSymbol:
        return "E0204";
    case DiagID::UndefinedType:
        return "E0205";
    case DiagID::TypeAliasCycle:
        return "E0206";
    case DiagID::RecursiveType:
        return "E0207";
    case DiagID::ImplOnNonStruct:
        return "E0208";
    case DiagID::DuplicateField:
        return "E0209";
    case DiagID::DuplicateVariant:
        return "E0210";
    case DiagID::DuplicateMethod:
        return "E0211";
    case DiagID::InvalidAttrTarget:
        return "E0212";
    case DiagID::InvalidAlignValue:
        return "E0213";
    case DiagID::InvalidPackedValue:
        return "E0214";
    case DiagID::VoidValueDisallowed:
        return "E0215";
    case DiagID::EmptyUnion:
        return "E0216";
    case DiagID::InvalidExportName:
        return "E0217";
    case DiagID::MissingMainOrEntry:
        return "E0218";

    case DiagID::TypeMismatch:
        return "E0301";
    case DiagID::CannotInferType:
        return "E0302";
    case DiagID::BehavioralInferenceDisallowed:
        return "E0303";
    case DiagID::InvalidGenericArity:
        return "E0304";
    case DiagID::InvalidGenericArg:
        return "E0305";
    case DiagID::GenericOpUnsupported:
        return "E0306";
    case DiagID::WrongCallArity:
        return "E0307";
    case DiagID::NotCallable:
        return "E0308";
    case DiagID::MemberNotFound:
        return "E0309";
    case DiagID::UseArrowForPointer:
        return "E0310";
    case DiagID::UseDotForValue:
        return "E0311";
    case DiagID::MethodReceiverMismatch:
        return "E0312";
    case DiagID::CannotModifyConstPtr:
        return "E0313";
    case DiagID::CannotDerefNonPtr:
        return "E0314";
    case DiagID::CannotOffsetVoidPtr:
        return "E0315";
    case DiagID::InvalidAddressOf:
        return "E0316";
    case DiagID::NotAssignable:
        return "E0317";
    case DiagID::InvalidCast:
        return "E0318";
    case DiagID::InvalidBinaryOp:
        return "E0319";
    case DiagID::InvalidUnaryOp:
        return "E0320";
    case DiagID::InvalidIndexTarget:
        return "E0321";
    case DiagID::MissingStructField:
        return "E0322";
    case DiagID::UnknownStructField:
        return "E0323";
    case DiagID::UnionInitRequiresOneField:
        return "E0324";
    case DiagID::UninitializedLetWithoutType:
        return "E0325";
    case DiagID::BreakOutsideLoop:
        return "E0326";
    case DiagID::ContinueOutsideLoop:
        return "E0327";
    case DiagID::InvalidConstExpr:
        return "E0328";
    case DiagID::ConstDivisionByZero:
        return "E0329";
    case DiagID::EnumValueOverflow:
        return "E0330";
    case DiagID::ArrayLengthNegativeOrZero:
        return "E0331";
    case DiagID::InvalidVaIntrinsic:
        return "E0332";
    case DiagID::VaArgTypePromotedWarning:
        return "W0333";
    case DiagID::MissingReturnValue:
        return "E0334";
    case DiagID::NonExhaustiveMatch:
        return "E0335";
    case DiagID::DuplicateMatchArm:
        return "E0336";
    case DiagID::InvalidMatchPattern:
        return "E0337";
    case DiagID::UnreachablePatternWarning:
        return "W0338";
    case DiagID::NotAStructOrUnion:
        return "E0339";
    case DiagID::UnknownAbiWarning:
        return "W0340";
    case DiagID::UnusedLocalWarning:
        return "W0341";
    case DiagID::InvalidMainSignature:
        return "E0342";
    case DiagID::GenericDepthExceeded:
        return "E0343";
    case DiagID::InvalidOffsetOf:
        return "E0344";
    case DiagID::ExpectedMutablePtr:
        return "E0345";

    case DiagID::LLVMVerifyFailed:
        return "E0501";
    case DiagID::TargetInitFailed:
        return "E0502";
    case DiagID::EmitFailed:
        return "E0503";
    case DiagID::LinkFailed:
        return "E0504";
    case DiagID::DriverInvalidArg:
        return "E0505";
    case DiagID::DriverNoInput:
        return "E0506";
    case DiagID::UnsupportedTargetAbi:
        return "E0507";
    case DiagID::LiteralOutOfRange:
        return "E0346";
    case DiagID::ArrayByValueInCAbi:
        return "E0347";
    case DiagID::MisalignedFieldRef:
        return "E0348";
    case DiagID::ConstIndexOutOfBounds:
        return "E0349";
    case DiagID::DuplicateParameter:
        return "E0219";
    case DiagID::ConflictingDeclaration:
        return "E0220";
    case DiagID::NestingTooDeep:
        return "E0120";
    }
    return "E9999";
}

TextDiagnosticPrinter::TextDiagnosticPrinter(std::ostream &os, bool useColor) : os_(os), useColor_(useColor)
{}

void TextDiagnosticPrinter::handleDiagnostic(const SourceManager &sm, const Diagnostic &diag)
{
    auto color = [&](const char *code) -> const char * { return useColor_ ? code : ""; };
    const char *levelStr = "error";
    const char *levelCol = "\033[1;31m";
    switch (diag.level)
    {
    case DiagLevel::Note:
        levelStr = "note";
        levelCol = "\033[1;36m";
        break;
    case DiagLevel::Warning:
        levelStr = "warning";
        levelCol = "\033[1;33m";
        break;
    case DiagLevel::Error:
        levelStr = "error";
        levelCol = "\033[1;31m";
        break;
    case DiagLevel::Fatal:
        levelStr = "fatal error";
        levelCol = "\033[1;31m";
        break;
    }

    if (diag.range.isValid())
    {
        auto lc = sm.getLineCol(diag.range.begin);
        os_ << color("\033[1m") << sm.getFilePath(diag.range.begin.fileID) << ":" << lc.line << ":" << lc.col << ": "
            << color(levelCol) << levelStr;
        if (diag.level != DiagLevel::Note)
        {
            os_ << "[" << diagCode(diag.id) << "]";
        }
        os_ << ": " << color("\033[0;1m") << diag.message << color("\033[0m") << "\n";

        auto lineText = sm.getLineText(diag.range.begin.fileID, lc.line);
        std::string lineNum = std::to_string(lc.line);
        std::string pad(lineNum.size(), ' ');

        os_ << " " << lineNum << " | " << lineText << "\n";
        os_ << " " << pad << " | ";

        uint32_t col0 = (lc.col > 0) ? (lc.col - 1) : 0;
        for (uint32_t i = 0; i < col0 && i < lineText.size(); ++i)
        {
            os_ << (lineText[i] == '\t' ? '\t' : ' ');
        }

        size_t spanLen = 1;
        if (diag.range.end.fileID == diag.range.begin.fileID && diag.range.end.offset > diag.range.begin.offset)
        {
            auto endLC = sm.getLineCol(diag.range.end);
            if (endLC.line == lc.line && endLC.col > lc.col)
            {
                spanLen = endLC.col - lc.col;
            }
            else if (col0 < lineText.size())
            {
                spanLen = lineText.size() - col0;
            }
        }
        spanLen = std::max<size_t>(1, spanLen);
        os_ << color(levelCol) << "^";
        for (size_t i = 1; i < spanLen; ++i)
            os_ << "~";
        os_ << color("\033[0m") << "\n";

        for (const auto &fix : diag.fixIts)
        {
            if (!fix.replacement.empty())
            {
                os_ << " " << pad << " | " << color("\033[1;32m") << "fix-it: replace with `" << fix.replacement << "`"
                    << color("\033[0m") << "\n";
            }
        }
    }
    else
    {
        os_ << color(levelCol) << levelStr;
        if (diag.level != DiagLevel::Note)
        {
            os_ << "[" << diagCode(diag.id) << "]";
        }
        os_ << ": " << color("\033[0;1m") << diag.message << color("\033[0m") << "\n";
    }
}

DiagnosticsEngine::DiagnosticsEngine(SourceManager &sm, std::unique_ptr<DiagnosticConsumer> consumer)
    : sm_(sm), consumer_(std::move(consumer))
{}

void DiagnosticsEngine::report(DiagID id, DiagLevel level, SourceRange range, std::string message,
                               std::vector<FixItHint> fixIts)
{
    if (aborted_)
        return;

    if (level == DiagLevel::Warning)
    {
        if (suppressWarnings_)
            return;
        if (warningsAsErrors_)
            level = DiagLevel::Error;
    }

    if (level == DiagLevel::Warning)
    {
        ++warningCount_;
    }
    else if (level == DiagLevel::Error || level == DiagLevel::Fatal)
    {
        ++errorCount_;
        if (errorCount_ > maxErrors_)
        {
            aborted_ = true;
            if (consumer_)
            {
                consumer_->handleDiagnostic(sm_,
                                            {id, DiagLevel::Fatal, "too many errors emitted, stopping now", range, {}});
            }
            return;
        }
    }

    if (consumer_)
    {
        consumer_->handleDiagnostic(sm_, {id, level, std::move(message), range, std::move(fixIts)});
    }
    if (level == DiagLevel::Fatal)
    {
        aborted_ = true;
    }
}

} // namespace krust
