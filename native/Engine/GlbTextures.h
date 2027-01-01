// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_GLB_TEXTURES_H
#define DUST3D_NATIVE_GLB_TEXTURES_H

#include "AtlasUvCompletion.h"
#include "Cancellation.h"
#include "EngineInternal.h"
#include "PngEncoding.h"
#include <algorithm>
#include <dust3d/base/object.h>
#include <dust3d/uv/source_texture_baker.h>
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
    /// Surface policies of imported models, in material order. Empty output has one material, which
    /// blends when any vertex color is translucent.
    std::vector<SourceTexturePolicy> materials;
    /// With `materials`, one material index for each original triangle.
    std::vector<uint32_t> triangleMaterials;
    /// A source bake packs a chart for each imported triangle, so ordinary mipmaps would blend neighbors.
    bool canUseMipmaps = true;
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
inline GlbTextures makeGlbTextures(const Object& object, const UvAtlas& atlas, const std::array<std::optional<TextureImage>, 5>& maps,
    size_t maximumPngBytes, const Dust3DCancellationToken* cancellation)
{
    if (!maps[0])
        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Textured GLB export requires its color atlas.");
    GlbTextures result;
    result.triangleUvs = completeAtlasUvs(object, atlas, cancellation);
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
