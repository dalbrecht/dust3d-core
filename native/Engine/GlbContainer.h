// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_GLB_CONTAINER_H
#define DUST3D_NATIVE_GLB_CONTAINER_H

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace dust3d::native {

inline constexpr size_t maximumGlbJsonBytes = 1024 * 1024;
inline constexpr size_t maximumAnimatedGlbJsonBytes = 64 * 1024 * 1024;

inline uint64_t glbPaddedSize(uint64_t chunkBytes)
{
    return (chunkBytes + 3) & ~uint64_t { 3 };
}

/// Return the greatest JSON length whose four-byte padding fits the remaining container budget.
inline size_t glbJsonByteLimit(size_t binaryBytes, size_t maximumBytes)
{
    constexpr auto limit = std::numeric_limits<uint32_t>::max();
    if (binaryBytes > limit)
        return 0;
    const auto totalLimit = std::min<uint64_t>(maximumBytes, limit);
    const auto overhead = 20 + (binaryBytes ? 8 + glbPaddedSize(binaryBytes) : 0);
    return overhead < totalLimit ? static_cast<size_t>((totalLimit - overhead) & ~uint64_t { 3 }) : 0;
}

/// Frame serialized glTF JSON and an optional binary payload as a GLB 2.0 container.
inline std::vector<uint8_t> encodeGlbContainer(std::string_view json, const std::vector<uint8_t>& binary, size_t maximumBytes)
{
    constexpr uint64_t limit = std::numeric_limits<uint32_t>::max();
    if (json.empty() || json.size() > limit || binary.size() > limit)
        throw std::length_error("Invalid GLB chunk size");
    if (json.size() > glbJsonByteLimit(binary.size(), maximumBytes))
        throw std::length_error("GLB container exceeds its byte limit");
    const auto jsonSize = glbPaddedSize(json.size());
    const auto binarySize = glbPaddedSize(binary.size());
    const auto total = 20 + jsonSize + (binary.empty() ? 0 : 8 + binarySize);

    std::vector<uint8_t> bytes;
    bytes.reserve(static_cast<size_t>(total));
    auto appendWord = [&](uint32_t word) {
        for (unsigned shift = 0; shift < 32; shift += 8)
            bytes.push_back(static_cast<uint8_t>(word >> shift));
    };
    appendWord(0x46546c67);
    appendWord(2);
    appendWord(static_cast<uint32_t>(total));
    appendWord(static_cast<uint32_t>(jsonSize));
    appendWord(0x4e4f534a);
    bytes.insert(bytes.end(), json.begin(), json.end());
    bytes.resize(20 + static_cast<size_t>(jsonSize), ' ');
    if (!binary.empty()) {
        appendWord(static_cast<uint32_t>(binarySize));
        appendWord(0x004e4942);
        bytes.insert(bytes.end(), binary.begin(), binary.end());
        bytes.resize(static_cast<size_t>(total), 0);
    }
    return bytes;
}

}
#endif
