#pragma once

#include <llvm/TargetParser/Triple.h>

#include <cstdint>
#include <string>

namespace krust {

enum class VaListKind {
    SysVX86_64,
    AAPCS64,
    Win64,
    GenericPtr,
};

class TargetInfo {
public:
    explicit TargetInfo(llvm::Triple triple);

    static TargetInfo host();
    static TargetInfo fromTripleString(const std::string &tripleStr);

    const llvm::Triple &triple() const { return triple_; }
    std::string tripleString() const { return triple_.str(); }

    uint64_t pointerSize() const { return pointerSize_; }
    uint64_t pointerAlign() const { return pointerAlign_; }
    uint64_t pointerBits() const { return pointerSize_ * 8; }
    bool isBigEndian() const { return bigEndian_; }

    uint64_t maxNaturalAlign() const { return maxNaturalAlign_; }

    bool isSysVX86_64() const {
        return triple_.getArch() == llvm::Triple::x86_64 && !triple_.isOSWindows();
    }
    bool isAArch64AAPCS() const {
        return triple_.getArch() == llvm::Triple::aarch64 && !triple_.isOSWindows();
    }
    bool isWin64() const {
        return (triple_.getArch() == llvm::Triple::x86_64 || triple_.getArch() == llvm::Triple::aarch64) &&
               triple_.isOSWindows();
    }

    VaListKind vaListKind() const { return vaListKind_; }
    uint64_t vaListSize() const;
    uint64_t vaListAlign() const;

    uint64_t intAlign(uint64_t byteSize) const;
    uint64_t floatAlign(uint64_t byteSize) const;

private:
    llvm::Triple triple_;
    uint64_t pointerSize_ = 8;
    uint64_t pointerAlign_ = 8;
    uint64_t maxNaturalAlign_ = 16;
    bool bigEndian_ = false;
    VaListKind vaListKind_ = VaListKind::SysVX86_64;
};

} // namespace krust
