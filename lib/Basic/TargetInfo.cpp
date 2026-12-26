#include "krust/Basic/TargetInfo.h"

#include <llvm/TargetParser/Host.h>

#include <algorithm>

namespace krust
{

TargetInfo::TargetInfo(llvm::Triple triple) : triple_(std::move(triple))
{
    bigEndian_ = !triple_.isLittleEndian();
    if (triple_.isArch64Bit())
    {
        pointerSize_ = 8;
        pointerAlign_ = 8;
        maxNaturalAlign_ = 16;
    }
    else if (triple_.isArch32Bit())
    {
        pointerSize_ = 4;
        pointerAlign_ = 4;
        maxNaturalAlign_ = triple_.isOSWindows() ? 8 : 4;
    }
    else
    {
        pointerSize_ = 8;
        pointerAlign_ = 8;
        maxNaturalAlign_ = 16;
    }

    if (isSysVX86_64())
    {
        vaListKind_ = VaListKind::SysVX86_64;
    }
    else if (isAArch64AAPCS())
    {
        vaListKind_ = VaListKind::AAPCS64;
    }
    else if (isWin64())
    {
        vaListKind_ = VaListKind::Win64;
    }
    else
    {
        vaListKind_ = VaListKind::GenericPtr;
    }
}

TargetInfo TargetInfo::host()
{
    return TargetInfo(llvm::Triple(llvm::sys::getDefaultTargetTriple()));
}

TargetInfo TargetInfo::fromTripleString(const std::string &tripleStr)
{
    if (tripleStr.empty())
        return host();
    return TargetInfo(llvm::Triple(llvm::Triple::normalize(tripleStr)));
}

uint64_t TargetInfo::vaListSize() const
{
    switch (vaListKind_)
    {
    case VaListKind::SysVX86_64:
        return 24;
    case VaListKind::AAPCS64:
        return 32;
    case VaListKind::Win64:
    case VaListKind::GenericPtr:
        return pointerSize_;
    }
    return pointerSize_;
}

uint64_t TargetInfo::vaListAlign() const
{
    switch (vaListKind_)
    {
    case VaListKind::SysVX86_64:
        return 8;
    case VaListKind::AAPCS64:
        return 8;
    case VaListKind::Win64:
    case VaListKind::GenericPtr:
        return pointerAlign_;
    }
    return pointerAlign_;
}

uint64_t TargetInfo::intAlign(uint64_t byteSize) const
{
    if (byteSize <= 1)
        return 1;
    if (byteSize <= 2)
        return 2;
    if (byteSize <= 4)
        return 4;
    if (byteSize <= 8)
        return std::min<uint64_t>(
            8, pointerSize_ == 4 && !triple_.isOSWindows() && triple_.getArch() == llvm::Triple::x86 ? 4 : 8);
    // i128 / u128 align to 16 on SysV x86_64 & AAPCS64
    return std::min<uint64_t>(16, maxNaturalAlign_);
}

uint64_t TargetInfo::floatAlign(uint64_t byteSize) const
{
    if (byteSize <= 4)
        return 4;
    return std::min<uint64_t>(8, pointerSize_ == 4 && triple_.getArch() == llvm::Triple::x86 ? 4 : 8);
}

} // namespace krust
