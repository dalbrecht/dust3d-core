// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_GLB_TEXTURES_H
#define DUST3D_NATIVE_GLB_TEXTURES_H

#include "Cancellation.h"
#include "EngineInternal.h"
#include "PngEncoding.h"
#include <algorithm>
#include <dust3d/base/object.h>
#include <dust3d/uv/uv_atlas_builder.h>
#include <optional>

namespace dust3d::native {

/// Encoded material maps and the atlas UVs that address them. Empty optional maps are absent.
struct GlbTextures {
    /// One entry for each original triangle.
    std::vector<std::array<Vector2, 3>> triangleUvs;
    std::vector<uint8_t> color;
    std::vector<uint8_t> normal;
    /// glTF packing: green roughness, blue metallic. Red is full so the map is also valid as occlusion.
    std::vector<uint8_t> metallicRoughness;
    std::vector<uint8_t> emissive;
};

/// Pack separate scalar maps the way glTF reads them. Either map can be absent, but not both.
inline TextureImage packGlbMetallicRoughness(const TextureImage* metallic, const TextureImage* roughness, const Dust3DCancellationToken* cancellation)
{
    const auto* shape = roughness ? roughness : metallic;
    if (!shape || (metallic && roughness && (metallic->width != roughness->width || metallic->height != roughness->height || metallic->pixels.size() != roughness->pixels.size())))
        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "GLB metallic and roughness maps must have matching dimensions.");
    TextureImage result { shape->width, shape->height, std::vector<uint8_t>(shape->pixels.size()) };
    for (size_t offset = 0; offset + 3 < result.pixels.size(); offset += 4) {
        if (offset % 16384 == 0)
            checkCancellation(cancellation);
        result.pixels[offset] = 255;
        result.pixels[offset + 1] = roughness ? roughness->pixels[offset] : 255;
        result.pixels[offset + 2] = metallic ? metallic->pixels[offset] : 0;
        result.pixels[offset + 3] = 255;
    }
    return result;
}

/// Copy packed UVs and give each triangle without one a single texel from a neighbor.
/// Mesh booleans can leave a few tiny slivers that belong to no component. They have no place
/// in the atlas, and refusing a whole model for them would block ordinary characters.
inline std::vector<std::array<Vector2, 3>> completeGlbUvs(const Object& object, const UvAtlas& atlas, const Dust3DCancellationToken* cancellation)
{
    const auto count = object.triangles.size();
    const auto& known = atlas.triangleUvKnown;
    if (atlas.triangleUvs.size() != count || known.size() != count || std::find(known.begin(), known.end(), 1) == known.end())
        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Textured GLB export requires packed UVs for the original triangles.");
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

/// Encode baked color, normal, metallic, roughness and emissive maps under one PNG quota.
inline GlbTextures makeGlbTextures(const Object& object, const UvAtlas& atlas, const std::array<std::optional<TextureImage>, 5>& maps,
    size_t maximumPngBytes, const Dust3DCancellationToken* cancellation)
{
    if (!maps[0])
        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Textured GLB export requires its color atlas.");
    GlbTextures result;
    result.triangleUvs = completeGlbUvs(object, atlas, cancellation);
    size_t remaining = maximumPngBytes;
    const auto encode = [&](const TextureImage& image) {
        checkCancellation(cancellation);
        // The PNG encoder reads a zero quota as its default.
        if (!remaining)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB textures exceed the PNG quota.");
        auto bytes = encodePng(image, remaining);
        remaining -= bytes.size();
        return bytes;
    };
    result.color = encode(*maps[0]);
    if (maps[1])
        result.normal = encode(*maps[1]);
    if (maps[2] || maps[3])
        result.metallicRoughness = encode(packGlbMetallicRoughness(maps[2] ? &*maps[2] : nullptr, maps[3] ? &*maps[3] : nullptr, cancellation));
    if (maps[4])
        result.emissive = encode(*maps[4]);
    checkCancellation(cancellation);
    return result;
}

}
#endif
