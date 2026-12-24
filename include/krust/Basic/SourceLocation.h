#pragma once

#include <cstdint>
#include <limits>

namespace krust {

using FileID = uint32_t;
inline constexpr FileID kInvalidFileID = std::numeric_limits<FileID>::max();

struct SourceLocation {
    FileID fileID = kInvalidFileID;
    uint32_t offset = 0;

    bool isValid() const { return fileID != kInvalidFileID; }
    bool isInvalid() const { return fileID == kInvalidFileID; }

    bool operator==(const SourceLocation &other) const = default;
};

struct SourceRange {
    SourceLocation begin;
    SourceLocation end;

    bool isValid() const { return begin.isValid() && end.isValid(); }
    static SourceRange fromSingle(SourceLocation loc) { return {loc, loc}; }
    static SourceRange merge(SourceRange a, SourceRange b) {
        if (!a.isValid()) return b;
        if (!b.isValid()) return a;
        SourceRange r;
        r.begin = (a.begin.fileID == b.begin.fileID && a.begin.offset <= b.begin.offset) ? a.begin : b.begin;
        r.end = (a.end.fileID == b.end.fileID && a.end.offset >= b.end.offset) ? a.end : b.end;
        return r;
    }
};

struct LineCol {
    uint32_t line = 1;
    uint32_t col = 1;
};

} // namespace krust
