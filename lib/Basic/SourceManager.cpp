#include "krust/Basic/SourceManager.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace krust
{

std::vector<uint32_t> SourceManager::computeLineOffsets(std::string_view text)
{
    std::vector<uint32_t> offsets;
    offsets.push_back(0);
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '\n')
        {
            offsets.push_back(static_cast<uint32_t>(i + 1));
        }
    }
    return offsets;
}

std::string SourceManager::canonicalizePath(const std::string &path)
{
    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(std::filesystem::path(path), ec);
    if (ec)
    {
        return std::filesystem::path(path).lexically_normal().string();
    }
    return canonical.string();
}

FileID SourceManager::addMemoryBuffer(std::string virtualPath, std::string content)
{
    FileID id = static_cast<FileID>(files_.size());
    SourceFile sf;
    sf.id = id;
    sf.path = std::move(virtualPath);
    sf.lineOffsets = computeLineOffsets(content);
    sf.content = std::move(content);
    pathMap_[sf.path] = id;
    files_.push_back(std::move(sf));
    return id;
}

std::optional<FileID> SourceManager::loadFile(const std::string &path, std::string *errorOut)
{
    std::string canon = canonicalizePath(path);
    if (auto it = pathMap_.find(canon); it != pathMap_.end())
    {
        return it->second;
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs)
    {
        if (errorOut)
        {
            *errorOut = "cannot open file '" + path + "'";
        }
        return std::nullopt;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    FileID id = static_cast<FileID>(files_.size());
    SourceFile sf;
    sf.id = id;
    sf.path = path;
    sf.content = oss.str();
    sf.lineOffsets = computeLineOffsets(sf.content);
    pathMap_[canon] = id;
    files_.push_back(std::move(sf));
    return id;
}

std::optional<FileID> SourceManager::findFile(const std::string &canonicalPath) const
{
    auto it = pathMap_.find(canonicalPath);
    if (it == pathMap_.end())
        return std::nullopt;
    return it->second;
}

const SourceFile *SourceManager::getFile(FileID id) const
{
    if (id >= files_.size())
        return nullptr;
    return &files_[id];
}

std::string_view SourceManager::getBuffer(FileID id) const
{
    const auto *f = getFile(id);
    if (!f)
        return {};
    return f->content;
}

std::string_view SourceManager::getFilePath(FileID id) const
{
    const auto *f = getFile(id);
    if (!f)
        return "<unknown>";
    return f->path;
}

LineCol SourceManager::getLineCol(SourceLocation loc) const
{
    const auto *f = getFile(loc.fileID);
    if (!f || f->lineOffsets.empty())
        return {1, 1};
    uint32_t clamped = std::min<uint32_t>(loc.offset, static_cast<uint32_t>(f->content.size()));
    auto it = std::upper_bound(f->lineOffsets.begin(), f->lineOffsets.end(), clamped);
    size_t lineIdx = (it == f->lineOffsets.begin()) ? 0 : static_cast<size_t>((it - f->lineOffsets.begin()) - 1);
    uint32_t lineStart = f->lineOffsets[lineIdx];
    return {static_cast<uint32_t>(lineIdx + 1), (clamped - lineStart) + 1};
}

std::string_view SourceManager::getLineText(FileID id, uint32_t line1Based) const
{
    const auto *f = getFile(id);
    if (!f || line1Based == 0 || line1Based > f->lineOffsets.size())
        return {};
    size_t start = f->lineOffsets[line1Based - 1];
    size_t end = f->content.size();
    if (line1Based < f->lineOffsets.size())
    {
        end = f->lineOffsets[line1Based];
        if (end > start && f->content[end - 1] == '\n')
            --end;
    }
    if (end > start && f->content[end - 1] == '\r')
        --end;
    return std::string_view(f->content).substr(start, end - start);
}

std::string_view SourceManager::getSlice(SourceRange range) const
{
    if (!range.isValid() || range.begin.fileID != range.end.fileID)
        return {};
    const auto *f = getFile(range.begin.fileID);
    if (!f)
        return {};
    size_t start = std::min<size_t>(range.begin.offset, f->content.size());
    size_t end = std::min<size_t>(range.end.offset, f->content.size());
    if (end < start)
        std::swap(start, end);
    return std::string_view(f->content).substr(start, end - start);
}

} // namespace krust
