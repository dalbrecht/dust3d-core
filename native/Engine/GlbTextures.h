// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_GLB_TEXTURES_H
#define DUST3D_NATIVE_GLB_TEXTURES_H

#include "Cancellation.h"
#include "EngineInternal.h"
#include "PngEncoding.h"
#include <dust3d/uv/uv_atlas_builder.h>
#include <optional>

namespace dust3d::native {

/// Encoded material maps and the atlas UVs that address them. Empty optional maps are absent.
struct GlbTextures {
    /// Borrowed, one entry for each original triangle.
    const std::vector<std::array<Vector2, 3>>* triangleUvs = nullptr;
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

/// Encode baked color, normal, metallic, roughness and emissive maps under one PNG quota.
/// The atlas must outlive the result. Every original triangle needs a packed UV.
inline GlbTextures makeGlbTextures(const UvAtlas& atlas, const std::array<std::optional<TextureImage>, 5>& maps,
    size_t maximumPngBytes, const Dust3DCancellationToken* cancellation)
{
    if (!maps[0])
        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Textured GLB export requires its color atlas.");
    if (atlas.triangleUvKnown.size() != atlas.triangleUvs.size()
        || std::any_of(atlas.triangleUvKnown.begin(), atlas.triangleUvKnown.end(), [](auto known) { return known != 1; }))
        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Textured GLB export requires complete packed UVs.");
    GlbTextures result;
    result.triangleUvs = &atlas.triangleUvs;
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
