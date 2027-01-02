// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_TEXTURE_LEVEL_SPACING_H_
#define DUST3D_NATIVE_TEXTURE_LEVEL_SPACING_H_
#include <dust3d/uv/source_uv_atlas.h>

namespace dust3d {
namespace native {
    struct TextureLevelSpacing {
        float atlas = ChartPacker::defaultPadding;
        float procedural = ChartPacker::defaultPadding;
    };
    /// Choose the spacing for the most additional texture levels, up to the requested number, that costs
    /// each chart little resolution. The baker still proves every level on the final layout.
    /// @param unspaced The atlas built from the same inputs with default spacing.
    TextureLevelSpacing textureLevelSpacing(const Object& object, const UvAtlas& legacy, SourceUvAtlasOptions options,
        const SourceUvAtlas& unspaced, const std::vector<UvMapPacker::Layout>& proceduralCharts, size_t smallestMap, size_t additionalLevels);
    /// The same choice for an atlas that holds only these procedural charts.
    float textureLevelSpacing(const std::vector<UvMapPacker::Layout>& charts, size_t smallestMap, size_t additionalLevels);
}
}
#endif
