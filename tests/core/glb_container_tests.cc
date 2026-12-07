// SPDX-License-Identifier: MIT
#include <native/Engine/GlbContainer.h>

int main()
{
    using dust3d::native::encodeGlbContainer;
    const std::vector<uint8_t> expected {
        'g', 'l', 'T', 'F', 2, 0, 0, 0, 36, 0, 0, 0,
        4, 0, 0, 0, 'J', 'S', 'O', 'N', '{', '}', ' ', ' ',
        4, 0, 0, 0, 'B', 'I', 'N', 0, 1, 2, 3, 0
    };
    if (encodeGlbContainer("{}", { 1, 2, 3 }, 36) != expected)
        return 1;
    try {
        encodeGlbContainer("{}", { 1, 2, 3 }, 35);
    } catch (const std::length_error&) {
        return 0;
    }
    return 1;
}
