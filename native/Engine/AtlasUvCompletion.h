// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_ATLAS_UV_COMPLETION_H
#define DUST3D_NATIVE_ATLAS_UV_COMPLETION_H

#include "Cancellation.h"
#include "EngineInternal.h"
#include <algorithm>
#include <dust3d/base/object.h>
#include <dust3d/uv/uv_atlas_builder.h>
#include <optional>

namespace dust3d::native {

/// Copy packed UVs and give each triangle without one a single texel from a neighbor.
/// Mesh booleans can leave a few tiny slivers that belong to no component. They have no place
/// in the atlas, and refusing a whole model for them would block ordinary characters.
inline std::vector<std::array<Vector2, 3>> completeAtlasUvs(const Object& object, const UvAtlas& atlas, const Dust3DCancellationToken* cancellation)
{
    const auto count = object.triangles.size();
    const auto& known = atlas.triangleUvKnown;
    if (atlas.triangleUvs.size() != count || known.size() != count || std::find(known.begin(), known.end(), 1) == known.end())
        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Textured export requires packed UVs for the original triangles.");
    auto result = atlas.triangleUvs;
    if (std::all_of(known.begin(), known.end(), [](auto value) { return value == 1; }))
        return result;
    std::vector<std::optional<Vector2>> texels(object.vertices.size());
    for (size_t face = 0; face < count; ++face) {
        if (face % 256 == 0)
            checkCancellation(cancellation);
        const auto& triangle = object.triangles[face];
        if (known[face] != 1 || triangle.size() != 3)
            continue;
        // A point inside the neighbor avoids its chart border.
        const auto& uv = result[face];
        for (const auto vertex : triangle)
            texels.at(vertex) = (uv[0] + uv[1] + uv[2]) / 3.0;
    }
    const auto anyTexel = **std::find_if(texels.begin(), texels.end(), [](const auto& texel) { return texel.has_value(); });
    for (size_t face = 0; face < count; ++face) {
        if (known[face] == 1)
            continue;
        const auto& triangle = object.triangles[face];
        const auto neighbor = std::find_if(triangle.begin(), triangle.end(), [&](auto vertex) { return texels.at(vertex).has_value(); });
        result[face].fill(neighbor == triangle.end() ? anyTexel : *texels[*neighbor]);
    }
    return result;
}

}
#endif
