#pragma once

#include "krust/Basic/SourceLocation.h"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace krust {

struct SourceFile {
    FileID id = kInvalidFileID;
    std::string path;
    std::string content;
    std::vector<uint32_t> lineOffsets; // byte offset of start of each 0-indexed line
};

class SourceManager {
public:
    FileID addMemoryBuffer(std::string virtualPath, std::string content);
    std::optional<FileID> loadFile(const std::string &path, std::string *errorOut = nullptr);
    std::optional<FileID> findFile(const std::string &canonicalPath) const;

    const SourceFile *getFile(FileID id) const;
    std::string_view getBuffer(FileID id) const;
    std::string_view getFilePath(FileID id) const;

    LineCol getLineCol(SourceLocation loc) const;
    std::string_view getLineText(FileID id, uint32_t line1Based) const;
    std::string_view getSlice(SourceRange range) const;

    static std::string canonicalizePath(const std::string &path);

private:
    static std::vector<uint32_t> computeLineOffsets(std::string_view text);

    std::vector<SourceFile> files_;
    std::unordered_map<std::string, FileID> pathMap_;
};

} // namespace krust
