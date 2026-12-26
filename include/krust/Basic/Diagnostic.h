#pragma once

#include "krust/Basic/SourceLocation.h"
#include "krust/Basic/SourceManager.h"

#include <memory>
#include <ostream>
#include <string>
#include <vector>

namespace krust {

enum class DiagLevel {
    Note,
    Warning,
    Error,
    Fatal,
};

struct FixItHint {
    SourceRange range;
    std::string replacement;
};

enum class DiagID {
    // Lexer (E00xx)
    InvalidChar,
    UnterminatedComment,
    UnterminatedString,
    UnterminatedByteLit,
    InvalidEscape,
    InvalidNumberLiteral,
    EmptyByteLiteral,
    MultiByteLiteral,

    // Parser (E01xx)
    ExpectedToken,
    ExpectedExpr,
    ExpectedType,
    ExpectedItem,
    ExpectedIdent,
    InvalidAttribute,
    UnexpectedToken,
    InvalidReceiver,
    InvalidAbi,
    InvalidPattern,
    ExpectedFieldInit,

    // Sema: Imports & Declarations (E02xx)
    FileNotFound,
    ImportCycle,
    DuplicateDeclaration,
    UndefinedSymbol,
    UndefinedType,
    TypeAliasCycle,
    RecursiveType,
    ImplOnNonStruct,
    DuplicateField,
    DuplicateVariant,
    DuplicateMethod,
    InvalidAttrTarget,
    InvalidAlignValue,
    InvalidPackedValue,
    VoidValueDisallowed,
    EmptyUnion,
    InvalidExportName,
    MissingMainOrEntry,

    // Sema: Type Checking & Inference (E03xx)
    TypeMismatch,
    CannotInferType,
    BehavioralInferenceDisallowed,
    InvalidGenericArity,
    InvalidGenericArg,
    GenericOpUnsupported,
    WrongCallArity,
    NotCallable,
    MemberNotFound,
    UseArrowForPointer,
    UseDotForValue,
    MethodReceiverMismatch,
    CannotModifyConstPtr,
    CannotDerefNonPtr,
    CannotOffsetVoidPtr,
    InvalidAddressOf,
    NotAssignable,
    InvalidCast,
    InvalidBinaryOp,
    InvalidUnaryOp,
    InvalidIndexTarget,
    MissingStructField,
    UnknownStructField,
    UnionInitRequiresOneField,
    UninitializedLetWithoutType,
    BreakOutsideLoop,
    ContinueOutsideLoop,
    InvalidConstExpr,
    ConstDivisionByZero,
    EnumValueOverflow,
    ArrayLengthNegativeOrZero,
    InvalidVaIntrinsic,
    VaArgTypePromotedWarning,
    MissingReturnValue,
    NonExhaustiveMatch,
    DuplicateMatchArm,
    InvalidMatchPattern,
    UnreachablePatternWarning,
    NotAStructOrUnion,
    UnknownAbiWarning,
    UnusedLocalWarning,
    InvalidMainSignature,
    GenericDepthExceeded,
    InvalidOffsetOf,
    ExpectedMutablePtr,

    // CodeGen / Driver (E05xx)
    LLVMVerifyFailed,
    TargetInitFailed,
    EmitFailed,
    LinkFailed,
    DriverInvalidArg,
    DriverNoInput,
    UnsupportedTargetAbi,

    // Added checks
    LiteralOutOfRange,
    ArrayByValueInCAbi,
    MisalignedFieldRef,
    ConstIndexOutOfBounds,
    DuplicateParameter,
    ConflictingDeclaration,
    NestingTooDeep,
};

struct Diagnostic {
    DiagID id;
    DiagLevel level;
    std::string message;
    SourceRange range;
    std::vector<FixItHint> fixIts;
};

class DiagnosticConsumer {
public:
    virtual ~DiagnosticConsumer() = default;
    virtual void handleDiagnostic(const SourceManager &sm, const Diagnostic &diag) = 0;
};

class TextDiagnosticPrinter final : public DiagnosticConsumer {
public:
    explicit TextDiagnosticPrinter(std::ostream &os, bool useColor = false);
    void handleDiagnostic(const SourceManager &sm, const Diagnostic &diag) override;

private:
    std::ostream &os_;
    bool useColor_;
};

class StoredDiagnosticConsumer final : public DiagnosticConsumer {
public:
    void handleDiagnostic(const SourceManager &sm, const Diagnostic &diag) override {
        (void)sm;
        diagnostics_.push_back(diag);
    }
    const std::vector<Diagnostic> &diagnostics() const { return diagnostics_; }
    void clear() { diagnostics_.clear(); }

private:
    std::vector<Diagnostic> diagnostics_;
};

const char *diagCode(DiagID id);

class DiagnosticsEngine {
public:
    DiagnosticsEngine(SourceManager &sm, std::unique_ptr<DiagnosticConsumer> consumer);

    void report(DiagID id, DiagLevel level, SourceRange range, std::string message,
                std::vector<FixItHint> fixIts = {});

    void error(DiagID id, SourceRange range, std::string message,
               std::vector<FixItHint> fixIts = {}) {
        report(id, DiagLevel::Error, range, std::move(message), std::move(fixIts));
    }
    void error(DiagID id, SourceLocation loc, std::string message,
               std::vector<FixItHint> fixIts = {}) {
        report(id, DiagLevel::Error, SourceRange::fromSingle(loc), std::move(message), std::move(fixIts));
    }
    void warn(DiagID id, SourceRange range, std::string message,
              std::vector<FixItHint> fixIts = {}) {
        report(id, DiagLevel::Warning, range, std::move(message), std::move(fixIts));
    }
    void note(DiagID id, SourceRange range, std::string message,
              std::vector<FixItHint> fixIts = {}) {
        report(id, DiagLevel::Note, range, std::move(message), std::move(fixIts));
    }
    void fatal(DiagID id, SourceRange range, std::string message) {
        report(id, DiagLevel::Fatal, range, std::move(message));
    }

    uint32_t errorCount() const { return errorCount_; }
    uint32_t warningCount() const { return warningCount_; }
    bool hasErrors() const { return errorCount_ > 0; }

    void setWarningsAsErrors(bool v) { warningsAsErrors_ = v; }
    void setSuppressWarnings(bool v) { suppressWarnings_ = v; }
    void setMaxErrors(uint32_t max) { maxErrors_ = max; }

    DiagnosticConsumer *consumer() const { return consumer_.get(); }

private:
    SourceManager &sm_;
    std::unique_ptr<DiagnosticConsumer> consumer_;
    uint32_t errorCount_ = 0;
    uint32_t warningCount_ = 0;
    uint32_t maxErrors_ = 100;
    bool warningsAsErrors_ = false;
    bool suppressWarnings_ = false;
    bool aborted_ = false;
};

} // namespace krust
