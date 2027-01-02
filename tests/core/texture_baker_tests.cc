// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
#include <dust3d/base/object.h>
#include <dust3d/uv/texture_baker.h>
#include <dust3d/uv/texture_baker_internal.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <native/Engine/GenerationPipeline.h>
#include <stdexcept>

namespace {
void require(bool value, const char* message)
{
    if (!value)
        throw std::runtime_error(message);
}
const dust3d::Uuid componentId("{cccccccc-cccc-4ccc-8ccc-cccccccccccc}");
const dust3d::Uuid imageId("{eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee}");
struct Fixture {
    dust3d::Object object;
    dust3d::UvAtlas atlas;
    dust3d::TextureBakeOptions options;
    Fixture()
    {
        object.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 } };
        object.triangles = { { 0, 1, 2 }, { 0, 2, 3 } };
        atlas.triangleUvs = { { dust3d::Vector2(0, 0), dust3d::Vector2(1, 0), dust3d::Vector2(1, 1) },
            { dust3d::Vector2(0, 0), dust3d::Vector2(1, 1), dust3d::Vector2(0, 1) } };
        atlas.triangleUvKnown = { 1, 1 };
        atlas.triangleComponentIds = { componentId, componentId };
        dust3d::UvMapPacker::Layout layout;
        layout.sourceId = componentId;
        layout.color = dust3d::Color(0.2, 0.4, 0.8);
        layout.width = layout.height = 1;
        for (size_t index = 0; index < object.triangles.size(); ++index) {
            const auto& triangle = object.triangles[index];
            layout.globalUv[{ dust3d::PositionKey(object.vertices[triangle[0]]), dust3d::PositionKey(object.vertices[triangle[1]]), dust3d::PositionKey(object.vertices[triangle[2]]) }] = atlas.triangleUvs[index];
        }
        atlas.layouts.push_back(layout);
        options.colorSize = 8;
        options.normalSize = 8;
        options.materialSize = 8;
    }
    dust3d::TextureBakeResult bake(const dust3d::TextureBakeInputs& inputs = {}) const
    {
        return dust3d::TextureBaker::bake(object, atlas, inputs, options);
    }
};
template <typename Action>
void rejects(Action action, dust3d::TextureBakeErrorCode code, const char* expectedCause = nullptr)
{
    try {
        action();
    } catch (const dust3d::TextureBakeError& error) {
        require(error.code() == code && *error.what(), "Typed bake error must preserve its cause");
        if (expectedCause)
            require(std::string(error.what()) == expectedCause, "Construction must propagate the original checkpoint cause unchanged");
        return;
    }
    throw std::runtime_error("Invalid bake unexpectedly succeeded");
}
void solidAndOwnership()
{
    Fixture fixture;
    auto result = fixture.bake();
    require(result.color.width == 8 && result.color.height == 8 && result.color.pixels.size() == 256, "Color output dimensions and storage must agree");
    for (size_t index = 0; index < result.color.pixels.size(); index += 4) {
        require(result.color.pixels[index] == 51 && result.color.pixels[index + 1] == 102 && result.color.pixels[index + 2] == 204 && result.color.pixels[index + 3] == 255, "Solid chart must bake its encoded color");
    }
    require(!result.normal && !result.metallic && !result.roughness && !result.emissive, "Absent material features must not allocate maps");
    require(result.tangents.size() == 2, "Tangents must follow original triangle order");
    require(result.payloadBytes >= result.color.pixels.size(), "Payload accounting must include output pixels");
    fixture.atlas.layouts[0].color = dust3d::Color(1, 0, 0);
    require(result.color.pixels[0] == 51 && fixture.bake().color.pixels[0] == 255, "Bake outputs must own pixels independently of inputs and later calls");
}
void materialsAndTransparency()
{
    Fixture fixture;
    fixture.atlas.layouts[0].color = dust3d::Color(0, 1, 0, 0);
    require(fixture.bake().color.pixels[3] == 0, "Transparent green is covered data rather than an empty sentinel");
    fixture.atlas.layouts[0].color = dust3d::Color(1, 0.5, 0);
    dust3d::TextureBakeInputs inputs;
    inputs.materials[componentId] = { 0.5, 0.25, 2 };
    const auto result = fixture.bake(inputs);
    require(result.metallic && result.roughness && result.emissive, "Active material features need owned maps");
    require(result.metallic->pixels[0] == 128 && result.roughness->pixels[0] == 64, "Scalar maps must round reference values");
    require(result.emissive->pixels[0] == 255 && result.emissive->pixels[1] == 128 && result.emissive->pixels[2] == 0, "RGBA8 emission clips strength at one");
}
void imageOrientation()
{
    Fixture fixture;
    fixture.options.colorSize = 2;
    fixture.atlas.layouts[0].id = imageId;
    std::vector<uint8_t> pixels = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255 };
    dust3d::TextureBakeInputs inputs;
    inputs.images[imageId] = { 2, 2, 8, pixels.size(), pixels.data() };
    require(fixture.bake(inputs).color.pixels == pixels, "Image chart must preserve pixels without solid color modulation");
    fixture.atlas.layouts[0].flipped = true;
    const std::vector<uint8_t> transposed = { 255, 0, 0, 255, 0, 0, 255, 255, 0, 255, 0, 255, 255, 255, 0, 255 };
    require(fixture.bake(inputs).color.pixels == transposed, "Flipped chart transposes UV image axes");
    inputs.images[imageId].rowStride = 7;
    rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::invalidInput);
}
void smallestMapCountsOnlyProducedMaps()
{
    Fixture fixture;
    fixture.options.colorSize = 64;
    fixture.options.materialSize = 32;
    fixture.options.normalSize = 16;
    const auto smallest = [&](const dust3d::TextureBakeInputs& inputs) {
        return dust3d::TextureBaker::smallestMapSize(fixture.object, fixture.atlas, inputs, fixture.options);
    };
    dust3d::TextureBakeInputs inputs;
    require(smallest(inputs) == 64, "Absent material and normal maps must not count");
    inputs.materials[componentId].metallic = 0.5;
    require(smallest(inputs) == 32, "A material map must count");
    dust3d::ClothFolds::Fold fold;
    fold.points = { { 0.5, 0, 0 }, { 0.5, 1, 0 } };
    fold.normals = { { 0, 0, 1 }, { 0, 0, 1 } };
    fold.width = 0.2;
    fold.depth = 0.04;
    inputs.surfaces[componentId].folds = { fold };
    require(smallest(inputs) == 32, "Folds without strength produce no normal map");
    inputs.surfaces[componentId].wrinkleStrength = 1;
    require(fixture.bake(inputs).normal.has_value() && smallest(inputs) == 16, "A normal map must count");
}
void surfaceDetails()
{
    Fixture fixture;
    fixture.options.colorSize = 64;
    fixture.options.normalSize = 64;
    dust3d::TextureBakeInputs inputs;
    auto& surface = inputs.surfaces[componentId];
    dust3d::SurfacePattern::Settings pattern;
    pattern.type = dust3d::SurfacePattern::Type::Spots;
    pattern.baseColor = dust3d::Color(1, 1, 1);
    pattern.patternColor = dust3d::Color(0, 0, 0);
    pattern.scale = 0.1;
    surface.pattern = pattern;
    const auto patterned = fixture.bake(inputs);
    auto minimum = uint8_t(255);
    auto maximum = uint8_t(0);
    for (size_t index = 0; index < patterned.color.pixels.size(); index += 4) {
        minimum = std::min(minimum, patterned.color.pixels[index]);
        maximum = std::max(maximum, patterned.color.pixels[index]);
    }
    require(maximum > minimum + 64, "World-space pattern must produce spatial color variation");
    dust3d::ClothFolds::Fold fold;
    fold.points = { { 0.5, 0, 0 }, { 0.5, 1, 0 } };
    fold.normals = { { 0, 0, 1 }, { 0, 0, 1 } };
    fold.width = 0.2;
    fold.depth = 0.04;
    surface.folds = { fold };
    surface.wrinkleStrength = 1;
    fixture.options.maximumSpatialGridEntries = 1;
    rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::limitExceeded);
    fixture.options.maximumSpatialGridEntries = 1000000;
    const auto folded = fixture.bake(inputs);
    require(folded.normal.has_value(), "Active cloth folds must generate a normal map");
    size_t nonflat = 0;
    for (size_t index = 0; index < folded.normal->pixels.size(); index += 4) {
        if (folded.normal->pixels[index] != 128 || folded.normal->pixels[index + 1] != 128)
            ++nonflat;
    }
    require(nonflat > 0, "Fold normal map must contain actual evaluated surface detail");
}
void obliqueFoldGutterKeepsTheNearestRasterSeed()
{
    Fixture fixture;
    fixture.options.colorSize = 64;
    fixture.options.normalSize = 256;
    const dust3d::Vector2 top(40.5 / 256, 10.8 / 256), right(70.5 / 256, 40.8 / 256);
    const dust3d::Vector2 bottom(40.5 / 256, 70.8 / 256), left(10.5 / 256, 40.8 / 256);
    fixture.atlas.triangleUvs = { { top, right, bottom }, { top, bottom, left } };
    auto& layout = fixture.atlas.layouts.front();
    layout.width = layout.height = 0.5;
    layout.globalUv.clear();
    for (size_t index = 0; index < fixture.object.triangles.size(); ++index) {
        const auto& triangle = fixture.object.triangles[index];
        layout.globalUv[{ dust3d::PositionKey(fixture.object.vertices[triangle[0]]), dust3d::PositionKey(fixture.object.vertices[triangle[1]]), dust3d::PositionKey(fixture.object.vertices[triangle[2]]) }] = fixture.atlas.triangleUvs[index];
    }

    dust3d::ClothFolds::Fold fold;
    fold.points = { { -1, 0.02, 0 }, { 1, 0.02, 0 } };
    fold.normals = { { 0, 0, 1 }, { 0, 0, 1 } };
    fold.width = 0.055;
    fold.depth = 0.12;
    dust3d::TextureBakeInputs inputs;
    auto& surface = inputs.surfaces[componentId];
    surface.folds = { fold };
    surface.wrinkleStrength = 1;
    const auto result = fixture.bake(inputs);
    require(result.normal.has_value(), "The cloth fixture must emit a normal map");
    const size_t edge = (10 * 256 + 40) * 4;
    require(result.normal->pixels[edge] == 200 && result.normal->pixels[edge + 1] == 200
            && result.normal->pixels[edge + 2] == 203,
        "The oblique edge gutter must retain a texel within the signed edge-distance limit");
}

void malformedSurfaceInputs()
{
    Fixture fixture;
    dust3d::TextureBakeInputs inputs;
    auto& surface = inputs.surfaces[componentId];
    surface.wrinkleStrength = std::numeric_limits<double>::quiet_NaN();
    rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::invalidInput);
    surface.wrinkleStrength = 0;
    surface.pattern = dust3d::SurfacePattern::Settings {};
    surface.pattern->scale = 0;
    rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::invalidInput);
    surface.pattern.reset();
    dust3d::UvAtlasGradient gradient;
    gradient.layoutIndex = 2;
    fixture.atlas.gradients = { gradient };
    rejects([&] { fixture.bake(); }, dust3d::TextureBakeErrorCode::invalidInput);
    fixture.atlas.gradients.clear();
    fixture.object.vertices[0] = { 1e30, 0, 0 };
    rejects([&] { fixture.bake(); }, dust3d::TextureBakeErrorCode::invalidInput);
}
void unsafeProceduralCoordinates()
{
    Fixture fixture;
    dust3d::TextureBakeInputs inputs;
    auto& surface = inputs.surfaces[componentId];
    surface.pattern = dust3d::SurfacePattern::Settings {};
    surface.pattern->type = dust3d::SurfacePattern::Type::Spots;
    surface.pattern->scale = 1e-4;
    for (auto& vertex : fixture.object.vertices)
        vertex[0] += 1e12;
    fixture.atlas.layouts[0].globalUv.clear();
    for (size_t index = 0; index < fixture.object.triangles.size(); ++index) {
        const auto& triangle = fixture.object.triangles[index];
        fixture.atlas.layouts[0].globalUv[{ dust3d::PositionKey(fixture.object.vertices[triangle[0]]), dust3d::PositionKey(fixture.object.vertices[triangle[1]]), dust3d::PositionKey(fixture.object.vertices[triangle[2]]) }] = fixture.atlas.triangleUvs[index];
    }
    rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::invalidInput);
}
void unsafeFoldGrid()
{
    Fixture fixture;
    dust3d::TextureBakeInputs inputs;
    auto& surface = inputs.surfaces[componentId];
    surface.wrinkleStrength = 1;
    dust3d::ClothFolds::Fold fold;
    fold.points = { { 1e12, 0, 0 }, { 1e12, 1, 0 } };
    fold.normals = { { 0, 0, 1 }, { 0, 0, 1 } };
    fold.width = 0.1;
    fold.depth = 0.01;
    surface.folds = { fold };
    rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::invalidInput);
}
void gradientQuantization()
{
    Fixture fixture;
    fixture.options.colorSize = 4;
    dust3d::UvAtlasGradient gradient;
    gradient.layoutIndex = 0;
    gradient.largeColor = dust3d::Color(1, 0, 0);
    gradient.smallColor = dust3d::Color(0, 0, 1);
    fixture.atlas.gradients = { gradient };
    const auto result = fixture.bake();
    require(result.color.pixels[4] == 159 && result.color.pixels[6] == 95, "Seam gradient samples a quantized 512-wide source with truncated channel interpolation");
    fixture.atlas.layouts[0].flipped = true;
    const auto transposed = fixture.bake();
    require(transposed.color.pixels[0] == transposed.color.pixels[12] && transposed.color.pixels[0] != transposed.color.pixels[48], "Flipped seam gradient transposes its source axis");
}
void sourceLessSeamsIgnoreSurfaceDetails()
{
    Fixture fixture;
    fixture.atlas.layouts[0].sourceId = dust3d::Uuid();
    dust3d::UvAtlasGradient gradient;
    gradient.layoutIndex = 0;
    gradient.largeColor = dust3d::Color(1, 0, 0);
    gradient.smallColor = dust3d::Color(0, 0, 1);
    fixture.atlas.gradients = { gradient };
    const auto baseline = fixture.bake();
    dust3d::TextureBakeInputs inputs;
    auto& surface = inputs.surfaces[dust3d::Uuid()];
    dust3d::SurfacePattern::Settings pattern;
    pattern.type = dust3d::SurfacePattern::Type::Spots;
    surface.pattern = pattern;
    dust3d::ClothFolds::Fold fold;
    fold.points = { { 0.5, 0, 0 }, { 0.5, 1, 0 } };
    fold.normals = { { 0, 0, 1 }, { 0, 0, 1 } };
    fold.width = 0.2;
    fold.depth = 0.04;
    surface.folds = { fold };
    surface.wrinkleStrength = 1;
    const auto result = fixture.bake(inputs);
    require(result.color.pixels == baseline.color.pixels, "Source-less seams must retain gradient colors despite null-key surface inputs");
    require(!result.normal && result.surfaceVertexIndexEntries == 0, "Source-less seams must not create procedural normals or vertex workspace");
    fixture.options.maximumPayloadBytes = baseline.payloadBytes;
    require(fixture.bake(inputs).payloadBytes == baseline.payloadBytes, "Source-less seams must not reserve normal output capacity");
}
void sourceLessSeamsIgnoreMaterials()
{
    Fixture fixture;
    fixture.atlas.layouts[0].sourceId = dust3d::Uuid();
    const auto baseline = fixture.bake();
    dust3d::TextureBakeInputs inputs;
    inputs.materials[dust3d::Uuid()] = { 0.75, 0.25, 1 };
    const auto ignored = fixture.bake(inputs);
    require(!ignored.metallic && !ignored.roughness && !ignored.emissive, "Null-key materials must not activate maps for source-less charts");
    fixture.options.maximumPayloadBytes = baseline.payloadBytes;
    require(fixture.bake(inputs).payloadBytes == baseline.payloadBytes, "Source-less charts must retain their exact material-free budget");
    fixture.options.maximumPayloadBytes = 0;
    auto component = fixture.atlas.layouts[0];
    component.sourceId = componentId;
    component.left = 0.5;
    component.width = 0.5;
    fixture.atlas.layouts[0].width = 0.5;
    fixture.atlas.layouts.push_back(component);
    inputs.materials[componentId] = { 0.5, 0.5, 0.5 };
    const auto mixed = fixture.bake(inputs);
    inputs.materials.erase(dust3d::Uuid());
    const auto expected = fixture.bake(inputs);
    require(mixed.metallic && mixed.roughness && mixed.emissive, "Real component materials must still activate output maps");
    require(mixed.metallic->pixels == expected.metallic->pixels && mixed.roughness->pixels == expected.roughness->pixels && mixed.emissive->pixels == expected.emissive->pixels, "Source-less charts must retain default scalar values when other components activate maps");
}
void fractionalSubTexelGradients()
{
    for (const bool flipped : { false, true }) {
        Fixture fixture;
        auto& layout = fixture.atlas.layouts[0];
        layout.left = layout.top = 0.4 / fixture.options.colorSize;
        layout.width = layout.height = 0.6 / fixture.options.colorSize;
        layout.flipped = flipped;
        dust3d::UvAtlasGradient gradient;
        gradient.layoutIndex = 0;
        gradient.largeColor = dust3d::Color(1, 0, 0);
        gradient.smallColor = dust3d::Color(0, 0, 1);
        fixture.atlas.gradients = { gradient };
        const auto result = fixture.bake();
        require(result.color.pixels[0] == 212 && result.color.pixels[2] == 42, "Fractional sub-texel gradients must sample the chart-local pixel center");
        std::vector<uint8_t> pixels(512 * 4);
        for (size_t index = 0; index < 512; ++index) {
            const double amount = static_cast<double>(index) / 511;
            pixels[index * 4] = static_cast<uint8_t>(255 * (1 - amount));
            pixels[index * 4 + 2] = static_cast<uint8_t>(255 * amount);
            pixels[index * 4 + 3] = 255;
        }
        fixture.atlas.gradients.clear();
        layout.id = imageId;
        dust3d::TextureBakeInputs inputs;
        inputs.images[imageId] = { 512, 1, 2048, pixels.size(), pixels.data() };
        require(fixture.bake(inputs).color.pixels == result.color.pixels, "Sub-texel gradients and equivalent images must agree in both orientations");
    }
}
void fractionalMultiTexelSources()
{
    std::vector<uint8_t> pixels(512 * 4);
    for (size_t index = 0; index < 512; ++index) {
        const double amount = static_cast<double>(index) / 511;
        pixels[index * 4] = static_cast<uint8_t>(255 * (1 - amount));
        pixels[index * 4 + 2] = static_cast<uint8_t>(255 * amount);
        pixels[index * 4 + 3] = 255;
    }
    for (const bool flipped : { false, true }) {
        Fixture fixture;
        fixture.options.colorSize = 128;
        auto& layout = fixture.atlas.layouts[0];
        layout.left = layout.top = 10.4 / 128;
        layout.width = layout.height = 2.4 / 128;
        layout.flipped = flipped;
        dust3d::UvAtlasGradient gradient;
        gradient.layoutIndex = 0;
        gradient.largeColor = dust3d::Color(1, 0, 0);
        gradient.smallColor = dust3d::Color(0, 0, 1);
        fixture.atlas.gradients = { gradient };
        const auto result = fixture.bake();
        fixture.atlas.gradients.clear();
        layout.id = imageId;
        dust3d::TextureBakeInputs inputs;
        inputs.images[imageId] = { 512, 1, 2048, pixels.size(), pixels.data() };
        const auto image = fixture.bake(inputs);
        const size_t interior = (11 * 128 + 11) * 4;
        require(image.color.pixels[interior] == 63 && image.color.pixels[interior + 2] == 191, "The Qt two-pixel scale selects source texel 383 in either chart orientation");
        const size_t edge = (13 * 128 + 13) * 4;
        require(image.color.pixels[edge] == 31 && image.color.pixels[edge + 2] == 223, "Dilation must copy the last painted gutter texel");
        const size_t firstPixelAlpha = (10 * 128 + 10) * 4 + 3;
        require(result.color.pixels[firstPixelAlpha] == 255, "Opaque gradient endpoints must stay opaque after interpolation");
        require(result.color.pixels == image.color.pixels, "Multi-texel fractional gradients must match equivalent image charts including gutters");
    }
}
void imageChartSourceTexelBoundaries()
{
    Fixture fixture;
    fixture.options.colorSize = 1024;
    auto& layout = fixture.atlas.layouts[0];
    layout.left = 100.5792236328125 / 1024;
    layout.top = 100.25 / 1024;
    layout.width = 767.0896606445312 / 1024;
    layout.height = 8.25 / 1024;
    layout.id = imageId;

    std::vector<uint8_t> pixels(512 * 4);
    for (size_t source = 0; source < 512; ++source) {
        pixels[source * 4] = static_cast<uint8_t>(source / 256);
        pixels[source * 4 + 1] = static_cast<uint8_t>(source % 256);
        pixels[source * 4 + 3] = 255;
    }
    dust3d::TextureBakeInputs inputs;
    inputs.images[imageId] = { 512, 1, pixels.size(), pixels.size(), pixels.data() };
    const auto baked = fixture.bake(inputs);
    const auto sourceAt = [&](size_t column) {
        const auto offset = (104 * 1024 + 100 + column) * 4;
        return baked.color.pixels[offset] * 256 + baked.color.pixels[offset + 1];
    };
    require(sourceAt(192) == 128 && sourceAt(383) == 255 && sourceAt(575) == 384,
        "An image chart must sample the Qt source texels at quarter and midpoint boundaries");

    fixture.options.colorSize = 2176;
    layout.left = layout.top = 24.25 / 2176;
    layout.width = 2150.25 / 2176;
    layout.height = 8.25 / 2176;
    const auto wide = fixture.bake(inputs);
    const size_t horizontal = (28 * 2176 + 24 + 2053) * 4;
    require(wide.color.pixels[horizontal] == 1 && wide.color.pixels[horizontal + 1] == 233,
        "The wide Qt chart restarts its horizontal fixed-point span");

    std::swap(layout.width, layout.height);
    layout.flipped = true;
    const auto rotated = fixture.bake(inputs);
    const size_t vertical = ((24 + 2053) * 2176 + 28) * 4;
    require(rotated.color.pixels[vertical] == 1 && rotated.color.pixels[vertical + 1] == 233,
        "A rotated chart follows the horizontal source span on its vertical atlas axis");
}

void fractionalColorBoundsSeedDilationAtTheDrawEdge()
{
    Fixture fixture;
    fixture.options.colorSize = 128;
    auto& lower = fixture.atlas.layouts.front();
    lower.left = 32.25 / 128;
    lower.top = 0.25;
    lower.width = 31.25 / 128;
    lower.height = 0.25;
    lower.color = dust3d::Color(1, 0, 0);
    auto upper = lower;
    upper.left = 69.25 / 128;
    upper.color = dust3d::Color(0, 1, 0);
    fixture.atlas.layouts.push_back(upper);

    const auto result = fixture.bake();
    const auto colorAt = [&](size_t x) {
        std::array<uint8_t, 4> pixel {};
        std::copy_n(result.color.pixels.data() + (40 * 128 + x) * 4, 4, pixel.begin());
        return pixel;
    };
    require(colorAt(65) == std::array<uint8_t, 4> { 255, 0, 0, 255 }
            && colorAt(66) == std::array<uint8_t, 4> { 0, 255, 0, 255 },
        "Dilation must start at the actual color chart draw bounds");
}

void fractionalMaterialBoundsSeedDilationAtTheDrawEdge()
{
    Fixture fixture;
    fixture.options.materialSize = 128;
    auto& left = fixture.atlas.layouts.front();
    left.left = 32.25 / 128;
    left.top = 0.25;
    left.width = 31.25 / 128;
    left.height = 0.25;
    auto right = left;
    right.left = 69.25 / 128;
    right.sourceId = imageId;
    fixture.atlas.layouts.push_back(right);

    dust3d::TextureBakeInputs inputs;
    inputs.materials[componentId] = { 0.85, 0.23, 0 };
    inputs.materials[imageId] = { 0.28, 0.75, 0 };
    const auto result = fixture.bake(inputs);
    require(result.metallic && result.roughness, "Authored scalar materials must produce both maps");
    const auto sample = [](const auto& image, size_t x) { return image.pixels[(40 * 128 + x) * 4]; };
    require(sample(*result.metallic, 65) == 217 && sample(*result.metallic, 66) == 71,
        "Metallic dilation must seed from the truncated painted extent");
    require(sample(*result.roughness, 65) == 59 && sample(*result.roughness, 66) == 191,
        "Roughness dilation must seed from the truncated painted extent");
}

void overlappingChartPaddingUsesSourceOver()
{
    Fixture fixture;
    fixture.options.colorSize = 128;
    auto& lower = fixture.atlas.layouts.front();
    lower.left = lower.top = 0.25;
    lower.width = 31.0 / 128;
    lower.height = 0.25;
    lower.id = imageId;
    auto upper = lower;
    upper.left = 0.5;
    upper.id = dust3d::Uuid("{dddddddd-dddd-4ddd-8ddd-dddddddddddd}");
    fixture.atlas.layouts.push_back(upper);

    const std::array<uint8_t, 4> below { 49, 15, 106, 127 };
    std::array<uint8_t, 4> above { 128, 130, 190, 91 };
    dust3d::TextureBakeInputs inputs;
    inputs.images[imageId] = { 1, 1, 4, 4, below.data(), dust3d::TextureImageRaster::alphaComposite };
    inputs.images[upper.id] = { 1, 1, 4, 4, above.data(), dust3d::TextureImageRaster::alphaComposite };
    const auto overlappingPixel = [&](const dust3d::TextureBakeResult& result) {
        std::array<uint8_t, 4> pixel {};
        std::copy_n(result.color.pixels.data() + (40 * 128 + 63) * 4, 4, pixel.begin());
        return pixel;
    };
    require(overlappingPixel(fixture.bake(inputs)) == std::array<uint8_t, 4> { 91, 75, 151, 173 },
        "Overlapping padding must use Qt's straight-atlas SourceOver");
    above[3] = 0;
    require(overlappingPixel(fixture.bake(inputs)) == std::array<uint8_t, 4> { 48, 14, 106, 127 },
        "Transparent upper padding must reveal the earlier chart");
}

void imageChartPaddedScale()
{
    Fixture fixture;
    fixture.options.colorSize = 4096;
    auto& layout = fixture.atlas.layouts[0];
    layout.left = layout.top = 0.004999999888241291;
    layout.width = 0.95346438884735107;
    layout.height = 8.25 / 4096;
    layout.id = imageId;
    std::vector<uint8_t> pixels(32 * 4);
    for (size_t x = 0; x < 32; ++x) {
        pixels[x * 4] = x < 16 ? 240 : 25;
        pixels[x * 4 + 3] = 255;
    }
    dust3d::TextureBakeInputs inputs;
    inputs.images[imageId] = { 32, 1, pixels.size(), pixels.size(), pixels.data() };
    const auto result = fixture.bake(inputs);
    const auto redAt = [&](size_t row) { return result.color.pixels[(row * 4096 + 1974) * 4]; };
    require(redAt(21) == 25, "The inner chart must retain the exact Qt source scale");
    require(redAt(20) == 240, "The top gutter must follow the independently scaled Qt padded image");

    std::swap(layout.width, layout.height);
    layout.flipped = true;
    const auto rotated = fixture.bake(inputs);
    const auto rotatedRedAt = [&](size_t column) { return rotated.color.pixels[(1974 * 4096 + column) * 4]; };
    require(rotatedRedAt(21) == 25, "The rotated inner chart must retain the exact Qt source scale");
    require(rotatedRedAt(20) == 240, "The rotated gutter must follow the transposed Qt padded image");
}

void magnifiedImageChartUsesDirectSampling()
{
    Fixture fixture;
    fixture.options.colorSize = 4096;
    auto& layout = fixture.atlas.layouts[0];
    layout.left = layout.top = 0.004999999888241291;
    layout.width = layout.height = 0.95346438884735107;
    layout.id = imageId;

    constexpr int sourceSize = 8;
    constexpr int innerOrigin = 21;
    constexpr int innerSize = 3905;
    constexpr int bleed = 32;
    std::vector<uint8_t> pixels(sourceSize * sourceSize * 4);
    for (int y = 0; y < sourceSize; ++y) {
        for (int x = 0; x < sourceSize; ++x) {
            const auto offset = (y * sourceSize + x) * 4;
            pixels[offset] = static_cast<uint8_t>(x);
            pixels[offset + 1] = static_cast<uint8_t>(y);
            pixels[offset + 3] = 255;
        }
    }
    dust3d::TextureBakeInputs inputs;
    inputs.images[imageId] = { sourceSize, sourceSize, sourceSize * 4, pixels.size(), pixels.data() };
    const auto image = fixture.bake(inputs);
    const auto sourceAt = [](int coordinate, int origin, int size) {
        const auto pixel = std::clamp(coordinate - origin, 0, size - 1);
        return ((2 * pixel + 1) * sourceSize - 1) / (2 * size);
    };
    size_t differences = 0;
    for (int y = 0; y < 4096; ++y) {
        for (int x = 0; x < 4096; ++x) {
            const bool inner = x >= innerOrigin && x < innerOrigin + innerSize
                && y >= innerOrigin && y < innerOrigin + innerSize;
            const int origin = inner ? innerOrigin : innerOrigin - bleed;
            const int size = inner ? innerSize : innerSize + 2 * bleed;
            const auto offset = (y * 4096 + x) * 4;
            differences += image.color.pixels[offset] != sourceAt(x, origin, size)
                || image.color.pixels[offset + 1] != sourceAt(y, origin, size)
                || image.color.pixels[offset + 2] != 0 || image.color.pixels[offset + 3] != 255;
        }
    }
    require(differences == 0, "A magnified image chart must match the full Qt diffuse atlas");
}

void clippedColorChartOrigins()
{
    const std::vector<uint8_t> pixels {
        255, 0, 0, 255, 0, 255, 0, 255,
        0, 0, 255, 255, 255, 255, 255, 255
    };
    dust3d::TextureBakeInputs inputs;
    inputs.images[imageId] = { 2, 2, 8, pixels.size(), pixels.data() };
    for (const bool flipped : { false, true }) {
        for (const double origin : { 1.25, 2.25 }) {
            Fixture fixture;
            fixture.options.colorSize = 256;
            auto& layout = fixture.atlas.layouts[0];
            layout.id = imageId;
            layout.left = layout.top = origin / fixture.options.colorSize;
            layout.width = layout.height = (flipped ? 102.5 : 101.5) / fixture.options.colorSize;
            layout.flipped = flipped;
            const auto image = fixture.bake(inputs);
            const size_t before = (52 * 256 + 52) * 4;
            const size_t after = (53 * 256 + 53) * 4;
            require(image.color.pixels[before + 1] == 0 && image.color.pixels[before + 2] == 0,
                "Clipping padded color charts must preserve the low source texel before the transition");
            require(image.color.pixels[after + 1] == 255 && image.color.pixels[after + 2] == 255,
                "Color charts must reach the high source texel at the Qt raster transition");
        }
    }
}
void invalidInputFamilies()
{
    for (int variant = 0; variant < 15; ++variant) {
        Fixture fixture;
        dust3d::TextureBakeInputs inputs;
        switch (variant) {
        case 0:
            fixture.atlas.layouts[0].color[0] = -0.1;
            break;
        case 1:
            fixture.options.maximumSpatialGridEntries = 0;
            break;
        case 2:
            fixture.options.maximumPayloadBytes = 256 * 1024 * 1024 + 1;
            break;
        case 3:
            fixture.object.triangles[0].resize(2);
            break;
        case 4:
            fixture.object.triangles[0][0] = fixture.object.vertices.size();
            break;
        case 5:
            fixture.atlas.triangleUvKnown[0] = 2;
            break;
        case 6:
            fixture.atlas.triangleUvs[0][0][0] = std::numeric_limits<double>::quiet_NaN();
            break;
        case 7:
            fixture.atlas.layouts[0].width = 2;
            break;
        case 8:
            fixture.atlas.layouts[0].globalUv.begin()->second[0][0] = 2;
            break;
        case 9:
            inputs.images[imageId] = {};
            break;
        case 10:
            inputs.materials[componentId].metallic = std::numeric_limits<double>::infinity();
            break;
        case 11:
            inputs.materials[componentId].roughness = 1.1;
            break;
        case 12:
            inputs.materials[componentId].emissive = -0.1;
            break;
        case 13:
            fixture.atlas.layouts[0].id = imageId;
            break;
        case 14:
            fixture.options.colorSize = 8193;
            break;
        }
        rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::invalidInput);
    }
    Fixture fixture;
    const std::vector<uint8_t> pixels(16, 255);
    dust3d::TextureBakeInputs inputs;
    inputs.images[imageId] = { 2, 2, 8, 15, pixels.data() };
    rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::invalidInput);
    inputs.images[imageId] = { 2, 2, std::numeric_limits<size_t>::max(), pixels.size(), pixels.data() };
    rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::invalidInput);
}
void invalidFoldFamilies()
{
    for (int variant = 0; variant < 4; ++variant) {
        Fixture fixture;
        dust3d::TextureBakeInputs inputs;
        auto& surface = inputs.surfaces[componentId];
        surface.wrinkleStrength = 1;
        dust3d::ClothFolds::Fold fold;
        fold.points = { { 0.5, 0, 0 }, { 0.5, 1, 0 } };
        fold.normals = { { 0, 0, 1 }, { 0, 0, 1 } };
        fold.width = 0.1;
        fold.depth = 0.01;
        if (variant == 0)
            fold.normals.pop_back();
        if (variant == 1)
            fold.points[0][0] = std::numeric_limits<double>::quiet_NaN();
        if (variant == 2)
            fold.normals[0] = { 0, 0, 0 };
        if (variant == 3)
            fixture.object.vertices[0] = { 0.2, 0, 0 };
        surface.folds = { fold };
        rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::invalidInput);
    }
}
void cancellationAfterValidation()
{
    Fixture fixture;
    std::atomic_bool cancelled(true);
    fixture.options.cancellation = &cancelled;
    rejects([&] { dust3d::detail::buildTextureTangents(fixture.object, fixture.atlas, fixture.options); }, dust3d::TextureBakeErrorCode::cancelled);
    cancelled.store(false);
    const auto result = dust3d::detail::buildTextureTangents(fixture.object, fixture.atlas, fixture.options);
    require(result.size() == 2 && result[0].known && result[1].known, "Uncancelled tangent stage must preserve actual triangle frames");
    cancelled.store(true);
    fixture.object.triangles.clear();
    rejects([&] { dust3d::detail::buildTextureTangents(fixture.object, fixture.atlas, fixture.options); }, dust3d::TextureBakeErrorCode::cancelled);
}
void denseSurfaceWork()
{
    Fixture fixture;
    fixture.options.colorSize = 256;
    fixture.object.vertices.clear();
    fixture.object.triangles.clear();
    fixture.atlas.triangleUvs.clear();
    fixture.atlas.triangleUvKnown.clear();
    fixture.atlas.triangleComponentIds.clear();
    auto& layout = fixture.atlas.layouts[0];
    layout.globalUv.clear();
    constexpr size_t divisions = 32;
    for (size_t y = 0; y <= divisions; ++y) {
        for (size_t x = 0; x <= divisions; ++x)
            fixture.object.vertices.push_back({ double(x) / divisions, double(y) / divisions, 0 });
    }
    auto append = [&](size_t a, size_t b, size_t c) {
        fixture.object.triangles.push_back({ a, b, c });
        std::array<dust3d::Vector2, 3> uvs;
        const std::array<size_t, 3> indices { a, b, c };
        for (size_t corner = 0; corner < 3; ++corner) {
            const auto& position = fixture.object.vertices[indices[corner]];
            uvs[corner] = { position.x(), position.y() };
        }
        fixture.atlas.triangleUvs.push_back(uvs);
        fixture.atlas.triangleUvKnown.push_back(1);
        fixture.atlas.triangleComponentIds.push_back(componentId);
        layout.globalUv[{ dust3d::PositionKey(fixture.object.vertices[a]), dust3d::PositionKey(fixture.object.vertices[b]), dust3d::PositionKey(fixture.object.vertices[c]) }] = uvs;
    };
    for (size_t y = 0; y < divisions; ++y) {
        for (size_t x = 0; x < divisions; ++x) {
            const auto a = y * (divisions + 1) + x;
            append(a, a + 1, a + divisions + 2);
            append(a, a + divisions + 2, a + divisions + 1);
        }
    }
    dust3d::TextureBakeInputs inputs;
    dust3d::SurfacePattern::Settings pattern;
    pattern.type = dust3d::SurfacePattern::Type::Spots;
    pattern.scale = 0.1;
    inputs.surfaces[componentId].pattern = pattern;
    const auto result = fixture.bake(inputs);
    const auto fullScan = fixture.object.triangles.size() * fixture.options.colorSize;
    std::cout << "Dense chart candidate visits: " << result.rasterTriangleVisits << " versus " << fullScan << " full-scan visits\n";
    require(result.rasterTriangleVisits > 0 && result.rasterTriangleVisits < fullScan / 8, "Dense procedural charts must visit row candidates rather than rescan every triangle");
    const dust3d::SurfacePattern expected(pattern, fixture.object.vertices);
    for (size_t y = 0; y < fixture.options.colorSize; y += 16) {
        for (size_t x = 0; x < fixture.options.colorSize; x += 16) {
            const auto color = expected.colorAt({ (x + 0.5) / fixture.options.colorSize, (y + 0.5) / fixture.options.colorSize, 0 }, { 0, 0, 1 }, 1.0 / fixture.options.colorSize);
            const auto offset = (y * fixture.options.colorSize + x) * 4;
            for (size_t channel = 0; channel < 3; ++channel)
                require(result.color.pixels[offset + channel] == static_cast<uint8_t>(std::lround(std::clamp(color[channel], 0.0, 1.0) * 255)), "Row scheduling must preserve world-space procedural pixels across dense triangle boundaries");
        }
    }
}
void inactiveSurfaceIndexing()
{
    Fixture fixture;
    require(fixture.bake().surfaceVertexIndexEntries == 0, "Ordinary solid baking must not index vertices for absent procedural details");
    dust3d::TextureBakeInputs inputs;
    inputs.materials[componentId] = { 0.5, 0.25, 0.1 };
    require(fixture.bake(inputs).surfaceVertexIndexEntries == 0, "Material-only baking must skip procedural vertex indexing");
    auto& surface = inputs.surfaces[componentId];
    surface.pattern = dust3d::SurfacePattern::Settings {};
    require(fixture.bake(inputs).surfaceVertexIndexEntries == 0, "Disabled pattern settings must not activate surface preparation");
    surface.pattern->type = dust3d::SurfacePattern::Type::Spots;
    require(fixture.bake(inputs).surfaceVertexIndexEntries == 4, "An active matching chart must retain its actual position index");
    fixture.atlas.layouts[0].sourceId = imageId;
    require(fixture.bake(inputs).surfaceVertexIndexEntries == 0, "Unmatched procedural inputs must not index geometry");
    fixture.atlas.layouts[0].sourceId = componentId;
    const std::vector<uint8_t> pixels(16, 255);
    inputs.images[imageId] = { 2, 2, 8, pixels.size(), pixels.data() };
    fixture.atlas.layouts[0].id = imageId;
    require(fixture.bake(inputs).surfaceVertexIndexEntries == 0, "Image charts must not activate unrelated world-space procedural work");
    fixture.atlas.layouts[0].id = {};
    fixture.atlas.layouts[0].globalUv.clear();
    require(fixture.bake(inputs).surfaceVertexIndexEntries == 0, "An empty procedural chart must not allocate a position index");
}
void serializedFoldNormals()
{
    Fixture fixture;
    dust3d::ClothFolds::Fold fold;
    fold.points = { { 0.5, 0, 0 }, { 0.5, 1, 0 } };
    const auto diagonal = 1.0 / std::sqrt(2.0);
    fold.normals = { { diagonal, 0, diagonal }, { diagonal, 0, diagonal } };
    fold.width = 0.2;
    fold.depth = 0.04;
    const auto decoded = dust3d::ClothFolds::deserialize(dust3d::ClothFolds::serialize({ fold }));
    require(decoded.size() == 1 && std::abs(decoded[0].normals[0].lengthSquared() - 1) > 1e-6, "Actual fold serialization must exercise rounded, non-unit normals");
    dust3d::TextureBakeInputs inputs;
    inputs.surfaces[componentId].folds = decoded;
    inputs.surfaces[componentId].wrinkleStrength = 1;
    const auto result = fixture.bake(inputs);
    require(result.normal.has_value(), "Inherited serialized folds must bake after safe normal normalization");
    require(inputs.surfaces.at(componentId).folds[0].normals[0].x() == decoded[0].normals[0].x(), "Normal normalization must not mutate caller-owned fold inputs");
}
void mandatoryBudgetBeforeSurfacePreparation()
{
    Fixture fixture;
    fixture.options.maximumPayloadBytes = 1;
    dust3d::TextureBakeInputs inputs;
    auto& surface = inputs.surfaces[componentId];
    surface.wrinkleStrength = 1;
    dust3d::ClothFolds::Fold fold;
    fold.points = { { 1e12, 0, 0 }, { 1e12, 1, 0 } };
    fold.normals = { { 0, 0, 1 }, { 0, 0, 1 } };
    fold.width = 0.1;
    fold.depth = 0.01;
    surface.folds = { fold };
    rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::limitExceeded);
}
void resolvedChartSources()
{
    dust3d::UvAtlas atlas;
    atlas.layouts.resize(2049);
    for (size_t index = 0; index < 1024; ++index) {
        dust3d::UvAtlasGradient gradient;
        gradient.layoutIndex = (1023 - index) * 2;
        atlas.gradients.push_back(gradient);
    }
    const std::vector<uint8_t> pixels(16, 255);
    dust3d::TextureBakeInputs inputs;
    atlas.layouts.back().id = imageId;
    atlas.layouts.back().sourceId = componentId;
    inputs.images[imageId] = { 2, 2, 8, pixels.size(), pixels.data() };
    inputs.materials[componentId] = { 0.5, 0.25, 0.1 };
    const auto sources = dust3d::detail::resolveTextureChartSources(atlas, inputs, {});
    require(sources.size() == atlas.layouts.size(), "Resolved source table must align with layout ordinals");
    for (size_t index = 0; index < 2048; ++index) {
        if (index % 2 == 0)
            require(sources[index].gradient && sources[index].gradient->layoutIndex == index, "Unsorted seam gradients must resolve directly to their layout");
        else
            require(!sources[index].gradient && !sources[index].image, "Ordinary charts must have explicit absent gradient/image pointers");
    }
    require(sources.back().image == &inputs.images.at(imageId) && sources.back().material.metallic == 0.5, "Image and material sources must resolve once to the correct chart");
    std::atomic_bool cancelled(true);
    dust3d::TextureBakeOptions options;
    options.cancellation = &cancelled;
    rejects([&] { dust3d::detail::resolveTextureChartSources(atlas, inputs, options); }, dust3d::TextureBakeErrorCode::cancelled);
    options.cancellation = nullptr;
    atlas.gradients.push_back(atlas.gradients.front());
    rejects([&] { dust3d::detail::resolveTextureChartSources(atlas, inputs, options); }, dust3d::TextureBakeErrorCode::invalidInput);
    atlas.gradients.pop_back();
    atlas.gradients[0].layoutIndex = atlas.layouts.size();
    rejects([&] { dust3d::detail::resolveTextureChartSources(atlas, inputs, options); }, dust3d::TextureBakeErrorCode::invalidInput);
    atlas.gradients[0].layoutIndex = 2046;
    inputs.images.clear();
    rejects([&] { dust3d::detail::resolveTextureChartSources(atlas, inputs, options); }, dust3d::TextureBakeErrorCode::invalidInput);
}
void subTexelCharts()
{
    Fixture fixture;
    fixture.options.colorSize = fixture.options.materialSize = 64;
    fixture.atlas.layouts[0].color = dust3d::Color(0, 0, 1);
    auto tiny = fixture.atlas.layouts[0];
    tiny.sourceId = imageId;
    tiny.color = dust3d::Color(1, 0, 0);
    tiny.left = tiny.top = 0.4;
    tiny.width = tiny.height = 0.001;
    tiny.globalUv.clear();
    fixture.atlas.triangleUvs[0] = { dust3d::Vector2(0.4, 0.4), dust3d::Vector2(0.401, 0.4), dust3d::Vector2(0.401, 0.401) };
    fixture.atlas.triangleComponentIds[0] = imageId;
    const auto& triangle = fixture.object.triangles[0];
    const std::array<dust3d::PositionKey, 3> key { dust3d::PositionKey(fixture.object.vertices[triangle[0]]), dust3d::PositionKey(fixture.object.vertices[triangle[1]]), dust3d::PositionKey(fixture.object.vertices[triangle[2]]) };
    fixture.atlas.layouts[0].globalUv.erase(key);
    tiny.globalUv[key] = fixture.atlas.triangleUvs[0];
    fixture.atlas.layouts.push_back(tiny);
    dust3d::TextureBakeInputs inputs;
    inputs.materials[imageId] = { 0.5, 0.25, 2 };
    const auto result = fixture.bake(inputs);
    const size_t offset = (25 * 64 + 25) * 4;
    require(result.color.pixels[offset] == 255 && result.color.pixels[offset + 2] == 0, "A positive sub-texel chart must retain its own color instead of neighbour dilation");
    require(result.metallic && result.roughness && result.emissive, "Sub-texel material charts must activate their maps");
    require(result.metallic->pixels[offset] == 128 && result.roughness->pixels[offset] == 64 && result.emissive->pixels[offset] == 255, "Sub-texel charts must retain scalar and emission samples");
    const std::vector<uint8_t> pixel { 0, 255, 0, 255 };
    fixture.atlas.layouts[1].id = imageId;
    inputs.images[imageId] = { 1, 1, 4, pixel.size(), pixel.data() };
    const auto image = fixture.bake(inputs);
    require(image.color.pixels[offset] == 0 && image.color.pixels[offset + 1] == 255, "Sub-texel image charts must sample valid source pixels without zero dimensions");
    auto& crossing = fixture.atlas.layouts[1];
    crossing.left = 25.8 / 64;
    crossing.width = 0.4 / 64;
    fixture.atlas.triangleUvs[0] = { dust3d::Vector2(crossing.left, crossing.top), dust3d::Vector2(crossing.left + crossing.width, crossing.top), dust3d::Vector2(crossing.left + crossing.width, crossing.top + crossing.height) };
    crossing.globalUv[key] = fixture.atlas.triangleUvs[0];
    const auto boundary = fixture.bake(inputs);
    require(boundary.color.pixels[offset + 1] == 255 && boundary.color.pixels[offset + 5] == 255, "A sub-texel chart crossing a pixel boundary must cover both intersecting texels");
    crossing.width = 1.2 / 64;
    fixture.atlas.triangleUvs[0][1][0] = crossing.left + crossing.width;
    fixture.atlas.triangleUvs[0][2][0] = crossing.left + crossing.width;
    crossing.globalUv[key] = fixture.atlas.triangleUvs[0];
    const auto fractional = fixture.bake(inputs);
    require(fractional.color.pixels[offset + 1] == 255 && fractional.color.pixels[offset + 5] == 255 && fractional.color.pixels[offset + 10] == 255, "A fractional chart span must cover its intersecting texels without erasing the next pixel");
    fixture.atlas.layouts[1].width = 0;
    require(fixture.bake(inputs).color.pixels[offset + 2] == 255, "A zero-area chart must remain empty");
}
void materialActivationCancellation()
{
    Fixture fixture;
    dust3d::TextureBakeInputs inputs;
    const auto absent = dust3d::detail::detectTextureMaterialMaps(fixture.atlas, inputs, fixture.options);
    require(!absent.hasMetallic && !absent.hasRoughness && !absent.hasEmissive, "Absent material records must not activate output maps");
    inputs.materials[componentId] = { 0.5, 1, 0 };
    const auto metal = dust3d::detail::detectTextureMaterialMaps(fixture.atlas, inputs, fixture.options);
    require(metal.hasMetallic && metal.hasRoughness && !metal.hasEmissive, "Metallic activation must include its companion roughness map");
    inputs.materials[componentId] = { 0, 0.25, 0.1 };
    const auto glowing = dust3d::detail::detectTextureMaterialMaps(fixture.atlas, inputs, fixture.options);
    require(!glowing.hasMetallic && glowing.hasRoughness && glowing.hasEmissive, "Roughness and emission must activate independently");
    std::atomic_bool cancelled(true);
    fixture.options.cancellation = &cancelled;
    rejects([&] { dust3d::detail::detectTextureMaterialMaps(fixture.atlas, inputs, fixture.options); }, dust3d::TextureBakeErrorCode::cancelled);
    fixture.atlas.layouts.clear();
    rejects([&] { dust3d::detail::detectTextureMaterialMaps(fixture.atlas, inputs, fixture.options); }, dust3d::TextureBakeErrorCode::cancelled);
}
void normalBudgetBeforeSurfaceWorkspace()
{
    Fixture fixture;
    const auto mandatory = fixture.bake().payloadBytes;
    const auto normalBytes = fixture.options.normalSize * fixture.options.normalSize * 4;
    fixture.options.maximumPayloadBytes = mandatory + normalBytes - 1;
    dust3d::TextureBakeInputs inputs;
    auto& surface = inputs.surfaces[componentId];
    surface.wrinkleStrength = 1;
    dust3d::ClothFolds::Fold fold;
    fold.points = { { 1e12, 0, 0 }, { 1e12, 1, 0 } };
    fold.normals = { { 0, 0, 1 }, { 0, 0, 1 } };
    fold.width = 0.2;
    fold.depth = 0.04;
    surface.folds = { fold };
    rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::limitExceeded);
    surface.folds[0].points = { { 0.5, 0, 0 }, { 0.5, 1, 0 } };
    fixture.options.maximumPayloadBytes = mandatory + normalBytes;
    const auto active = fixture.bake(inputs);
    require(active.normal && active.payloadBytes == mandatory + normalBytes, "An exact normal-map payload budget must succeed");
    auto ignored = surface.folds[0];
    ignored.points = { { 1e12, 1e12, 0 }, { 1e12, 1e12, 0 } };
    surface.folds.push_back(ignored);
    const auto mixed = fixture.bake(inputs);
    require(mixed.normal && mixed.normal->pixels == active.normal->pixels && mixed.payloadBytes == active.payloadBytes, "Collapsed outlying folds must be ignored before spatial preflight as in the inherited constructor");
    surface.folds.pop_back();
    surface.folds[0].points = { { 0.5, 0.5, 0 }, { 0.5, 0.5, 0 } };
    fixture.options.maximumPayloadBytes = mandatory;
    const auto collapsed = fixture.bake(inputs);
    require(!collapsed.normal && collapsed.payloadBytes == mandatory && collapsed.surfaceVertexIndexEntries == 0, "Collapsed folds must not reserve normal output or prepare a spatial index");
    surface.folds[0].points = { { 0.5, 0, 0 }, { 0.5, 1, 0 } };
    for (auto& triangle : fixture.atlas.triangleUvs)
        triangle = {};
    for (auto& entry : fixture.atlas.layouts[0].globalUv)
        entry.second = {};
    const auto degenerate = fixture.bake(inputs);
    require(!degenerate.normal && degenerate.payloadBytes == mandatory, "Degenerate UV charts must preserve an exact normal-free budget");
    fixture.options.maximumPayloadBytes = mandatory + normalBytes;
    const auto spare = fixture.bake(inputs);
    require(!spare.normal && spare.payloadBytes == mandatory, "Unused normal reservations must not inflate retained output accounting");
    Fixture collinear;
    collinear.options.maximumPayloadBytes = mandatory;
    collinear.object.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 2, 0, 0 }, { 3, 0, 0 } };
    collinear.atlas.layouts[0].globalUv.clear();
    for (size_t index = 0; index < collinear.object.triangles.size(); ++index) {
        const auto& triangle = collinear.object.triangles[index];
        collinear.atlas.layouts[0].globalUv[{ dust3d::PositionKey(collinear.object.vertices[triangle[0]]), dust3d::PositionKey(collinear.object.vertices[triangle[1]]), dust3d::PositionKey(collinear.object.vertices[triangle[2]]) }] = collinear.atlas.triangleUvs[index];
    }
    const auto noGeometry = collinear.bake(inputs);
    require(!noGeometry.normal && noGeometry.payloadBytes == mandatory, "World-degenerate charts must not require normal-map capacity");
}
void degenerateNormalWitnessRun()
{
    Fixture fixture;
    fixture.object.vertices.clear();
    fixture.object.triangles.clear();
    fixture.atlas.triangleUvs.clear();
    fixture.atlas.triangleUvKnown.clear();
    fixture.atlas.triangleComponentIds.clear();
    fixture.atlas.layouts[0].globalUv.clear();
    for (size_t index = 0; index < 97; ++index) {
        const auto first = fixture.object.vertices.size();
        const double x = index * 3;
        fixture.object.vertices.push_back({ x, 0, 0 });
        fixture.object.vertices.push_back({ x + 1, 0, 0 });
        fixture.object.vertices.push_back({ x + 2, index == 96 ? 1.0 : 0.0, 0 });
        fixture.object.triangles.push_back({ first, first + 1, first + 2 });
        fixture.atlas.triangleUvs.push_back({ dust3d::Vector2(0, 0), dust3d::Vector2(1, 0), dust3d::Vector2(1, 1) });
        fixture.atlas.triangleUvKnown.push_back(1);
        fixture.atlas.triangleComponentIds.push_back(componentId);
        fixture.atlas.layouts[0].globalUv[{ dust3d::PositionKey(fixture.object.vertices[first]), dust3d::PositionKey(fixture.object.vertices[first + 1]), dust3d::PositionKey(fixture.object.vertices[first + 2]) }] = fixture.atlas.triangleUvs.back();
    }
    const auto mandatory = fixture.bake().payloadBytes;
    fixture.options.maximumPayloadBytes = mandatory;
    dust3d::TextureBakeInputs inputs;
    auto& surface = inputs.surfaces[componentId];
    surface.wrinkleStrength = 1;
    dust3d::ClothFolds::Fold fold;
    fold.points = { { 0, 0, 0 }, { 1, 0, 0 } };
    fold.normals = { { 0, 0, 1 }, { 0, 0, 1 } };
    fold.width = 0.2;
    fold.depth = 0.04;
    surface.folds = { fold };
    rejects([&] { fixture.bake(inputs); }, dust3d::TextureBakeErrorCode::limitExceeded);
    fixture.object.vertices.back()[1] = 0;
    fixture.atlas.layouts[0].globalUv.clear();
    for (size_t index = 0; index < fixture.object.triangles.size(); ++index) {
        const auto& triangle = fixture.object.triangles[index];
        fixture.atlas.layouts[0].globalUv[{ dust3d::PositionKey(fixture.object.vertices[triangle[0]]), dust3d::PositionKey(fixture.object.vertices[triangle[1]]), dust3d::PositionKey(fixture.object.vertices[triangle[2]]) }] = fixture.atlas.triangleUvs[index];
    }
    const auto inactive = fixture.bake(inputs);
    require(!inactive.normal && inactive.payloadBytes == mandatory, "A long world-degenerate witness run must preserve its exact normal-free budget");
}
void chartNormalCancellation()
{
    dust3d::detail::SurfaceTriangle triangle;
    triangle.positions = { dust3d::Vector3(0, 0, 0), dust3d::Vector3(1, 0, 0), dust3d::Vector3(0, 1, 0) };
    triangle.vertices = { 0, 1, 2 };
    const auto normals = dust3d::detail::computeTextureChartNormals(3, { triangle }, {});
    require(normals.size() == 3 && normals[0].z() == 1 && normals[1].z() == 1 && normals[2].z() == 1, "Chart normal stage must retain area-weighted unit normals");
    std::atomic_bool cancelled(true);
    dust3d::TextureBakeOptions options;
    options.cancellation = &cancelled;
    rejects([&] { dust3d::detail::computeTextureChartNormals(3, { triangle }, options); }, dust3d::TextureBakeErrorCode::cancelled);
    rejects([&] { dust3d::detail::computeTextureChartNormals(0, {}, options); }, dust3d::TextureBakeErrorCode::cancelled);
    options.cancellation = nullptr;
    auto perpendicular = triangle;
    perpendicular.positions = { dust3d::Vector3(0, 0, 0), dust3d::Vector3(0, 0, 3), dust3d::Vector3(1, 0, 0) };
    perpendicular.vertices = { 0, 3, 1 };
    const auto weighted = dust3d::detail::computeTextureChartNormals(5, { triangle, perpendicular }, options);
    require(std::abs(weighted[0].y() - 3 / std::sqrt(10.0)) < 1e-12 && std::abs(weighted[0].z() - 1 / std::sqrt(10.0)) < 1e-12 && weighted[4].lengthSquared() == 0, "Chart normals must retain face-area weighting and unused zero vertices");
    triangle.vertices[0] = 3;
    rejects([&] { dust3d::detail::computeTextureChartNormals(3, { triangle }, options); }, dust3d::TextureBakeErrorCode::invalidInput);
}
void rowEventCancellation()
{
    std::set<size_t> active { 1, 3, 5 };
    dust3d::detail::applyTextureRowEvents({ 1, 5 }, { 2, 4, 6 }, active, {});
    require(active == std::set<size_t>({ 2, 3, 4, 6 }), "Row event application must preserve sorted paint priority");
    const auto before = active;
    std::atomic_bool cancelled(true);
    dust3d::TextureBakeOptions options;
    options.cancellation = &cancelled;
    rejects([&] { dust3d::detail::applyTextureRowEvents({ 2, 3 }, { 7, 8 }, active, options); }, dust3d::TextureBakeErrorCode::cancelled);
    require(active == before, "An already-cancelled row stage must not mutate its active set");
    rejects([&] { dust3d::detail::applyTextureRowEvents({}, {}, active, options); }, dust3d::TextureBakeErrorCode::cancelled);
    std::vector<size_t> ending, starting;
    for (size_t index = 0; index < 4096; ++index) {
        ending.push_back(index);
        starting.push_back(index + 4096);
    }
    active.clear();
    dust3d::detail::applyTextureRowEvents({}, ending, active, {});
    dust3d::detail::applyTextureRowEvents(ending, starting, active, {});
    require(active.size() == 4096 && *active.begin() == 4096 && *active.rbegin() == 8191, "Large start/end batches must retain every candidate in sorted order");
}
std::vector<dust3d::ClothFolds::Fold> constructionFolds()
{
    dust3d::ClothFolds::Fold fold;
    fold.width = 0.2;
    fold.depth = 0.04;
    for (size_t index = 0; index < 128; ++index) {
        fold.points.push_back({ 0.5, index / 127.0, 0 });
        fold.normals.push_back({ 0, 0, 1 });
    }
    return { fold };
}
void foldConstructionCancellation()
{
    const auto folds = constructionFolds();
    using Stage = dust3d::ClothFolds::ConstructionStage;
    for (const auto stage : { Stage::preparingFolds, Stage::buildingGrid, Stage::sortingGrid }) {
        size_t checkpoints = 0;
        rejects([&] {
            dust3d::ClothFolds constructed(folds, 1, [&](Stage current) {
                if (current == stage && ++checkpoints == 3)
                    throw dust3d::TextureBakeError(dust3d::TextureBakeErrorCode::cancelled, "Cancelled during fold construction");
            });
        },
            dust3d::TextureBakeErrorCode::cancelled);
        require(checkpoints == 3, "Each actual construction phase must expose periodic cancellation checkpoints");
    }
}
void patternConstructionCancellation()
{
    std::vector<dust3d::Vector3> points;
    for (size_t index = 0; index < 1024; ++index)
        points.push_back({ (index % 32) / 31.0, (index / 32) / 31.0, 0 });
    dust3d::SurfacePattern::Settings settings;
    settings.type = dust3d::SurfacePattern::Type::Spots;
    using Stage = dust3d::SurfacePattern::ConstructionStage;
    for (const auto stage : { Stage::centering, Stage::covariance }) {
        size_t checkpoints = 0;
        rejects([&] {
            dust3d::SurfacePattern constructed(settings, points, [&](Stage current) {
                if (current == stage && ++checkpoints == 3)
                    throw dust3d::TextureBakeError(dust3d::TextureBakeErrorCode::cancelled, "Cancelled during pattern construction");
            });
        },
            dust3d::TextureBakeErrorCode::cancelled);
        require(checkpoints == 3, "Both pattern point scans must expose periodic construction checkpoints");
    }
}
void constructionCheckpointCompatibility()
{
    const auto folds = constructionFolds();
    dust3d::ClothFolds legacy(folds, 0.7);
    size_t calls = 0;
    dust3d::ClothFolds observed(folds, 0.7, [&](dust3d::ClothFolds::ConstructionStage) { ++calls; });
    require(calls > 3 && legacy.foldCount() == observed.foldCount(), "Opt-in fold checkpoints must preserve ordinary construction");
    for (size_t index = 0; index < 32; ++index) {
        const dust3d::Vector3 position((index % 8 + 0.5) / 8, (index / 8 + 0.5) / 4, 0);
        dust3d::Vector3 expectedNormal, actualNormal;
        double expectedCavity = 0, actualCavity = 0;
        legacy.evaluate(position, { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 }, 1.0 / 64, &expectedNormal, &expectedCavity);
        observed.evaluate(position, { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 }, 1.0 / 64, &actualNormal, &actualCavity);
        require((expectedNormal - actualNormal).lengthSquared() < 1e-24 && std::abs(expectedCavity - actualCavity) < 1e-12, "Construction checkpoints must preserve actual fold normal/cavity samples");
    }
    std::vector<dust3d::Vector3> points;
    for (size_t index = 0; index < 1024; ++index)
        points.push_back({ (index % 32) / 31.0, (index / 32) / 31.0, 0 });
    dust3d::SurfacePattern::Settings settings;
    settings.type = dust3d::SurfacePattern::Type::Spots;
    dust3d::SurfacePattern oldPattern(settings, points);
    size_t patternCalls = 0;
    dust3d::SurfacePattern newPattern(settings, points, [&](dust3d::SurfacePattern::ConstructionStage) { ++patternCalls; });
    require(patternCalls > 3 && (oldPattern.longAxis() - newPattern.longAxis()).lengthSquared() < 1e-24, "Pattern checkpoints must preserve the principal surface axis");
    for (size_t index = 0; index < 32; ++index) {
        const dust3d::Vector3 position(index / 31.0, 0.4, 0);
        const auto expected = oldPattern.colorAt(position, { 0, 0, 1 }, 1.0 / 128);
        const auto actual = newPattern.colorAt(position, { 0, 0, 1 }, 1.0 / 128);
        for (size_t channel = 0; channel < 4; ++channel)
            require(expected[channel] == actual[channel], "Pattern checkpoint construction must preserve every color channel");
    }
    std::weak_ptr<int> callbackLifetime;
    std::unique_ptr<dust3d::ClothFolds> retainedFolds;
    {
        const auto guard = std::make_shared<int>(7);
        callbackLifetime = guard;
        retainedFolds = std::make_unique<dust3d::ClothFolds>(folds, 1, [guard](dust3d::ClothFolds::ConstructionStage) { require(*guard == 7, "Fold checkpoint context must be live during construction"); });
    }
    require(callbackLifetime.expired() && retainedFolds->foldCount() == 1, "Fold construction must not retain borrowed checkpoint state");
    std::unique_ptr<dust3d::SurfacePattern> retainedPattern;
    {
        const auto guard = std::make_shared<int>(7);
        callbackLifetime = guard;
        retainedPattern = std::make_unique<dust3d::SurfacePattern>(settings, points, [guard](dust3d::SurfacePattern::ConstructionStage) { require(*guard == 7, "Pattern checkpoint context must be live during construction"); });
    }
    require(callbackLifetime.expired() && retainedPattern->settings().type == settings.type, "Pattern construction must not retain borrowed checkpoint state");
    rejects([&] { dust3d::ClothFolds value(folds, 1, [](dust3d::ClothFolds::ConstructionStage) { throw dust3d::TextureBakeError(dust3d::TextureBakeErrorCode::cancelled, "original fold checkpoint cause"); }); }, dust3d::TextureBakeErrorCode::cancelled, "original fold checkpoint cause");
    rejects([&] { dust3d::SurfacePattern value(settings, points, [](dust3d::SurfacePattern::ConstructionStage) { throw dust3d::TextureBakeError(dust3d::TextureBakeErrorCode::cancelled, "original pattern checkpoint cause"); }); }, dust3d::TextureBakeErrorCode::cancelled, "original pattern checkpoint cause");
}
void foldEvaluationCancellation()
{
    dust3d::ClothFolds::Fold fold;
    fold.points = { { 0.5, 0, 0 }, { 0.5, 1, 0 } };
    fold.normals = { { 0, 0, 1 }, { 0, 0, 1 } };
    fold.width = 0.2;
    fold.depth = 0.04;
    const dust3d::ClothFolds folds(std::vector<dust3d::ClothFolds::Fold>(1024, fold), 1);
    const dust3d::Vector3 position(0.5, 0.5, 0), normal(0, 0, 1), tangent(1, 0, 0), bitangent(0, 1, 0);
    for (const bool normals : { false, true }) {
        size_t calls = 0;
        const auto checkpoint = [&] {
            if (++calls == 3)
                throw dust3d::TextureBakeError(dust3d::TextureBakeErrorCode::cancelled, "Fold evaluation cancelled during segment visits");
        };
        rejects([&] {
            if (normals) {
                dust3d::Vector3 result;
                folds.evaluate(position, normal, tangent, bitangent, 0.01, &result, nullptr, checkpoint);
            } else {
                folds.heightAt(position, normal, nullptr, checkpoint);
            }
        },
            dust3d::TextureBakeErrorCode::cancelled, "Fold evaluation cancelled during segment visits");
        require(calls == 3, "Cancellation must reach the dense segment loop");
    }
    size_t calls = 0;
    const auto checkpoint = [&] { ++calls; };
    double oldCavity = 0, newCavity = 0;
    dust3d::Vector3 oldNormal, newNormal;
    folds.evaluate(position, normal, tangent, bitangent, 0.01, &oldNormal, &oldCavity);
    folds.evaluate(position, normal, tangent, bitangent, 0.01, &newNormal, &newCavity, checkpoint);
    require(calls >= 25 && oldCavity == newCavity && (oldNormal - newNormal).lengthSquared() == 0, "All five normal samples must poll while preserving legacy evaluation output");
}
void generatedFixtures(const std::string& directory)
{
    for (const std::string name : { "Capsule.ds3", "Sword.ds3", "RoundedCrossing.ds3" }) {
        std::ifstream stream(directory + "/" + name, std::ios::binary);
        require(stream.good(), "Texture fixture must exist");
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        std::lock_guard<std::mutex> lock(dust3d::native::engineMutex());
        std::string warning;
        auto snapshot = dust3d::native::readDocument(bytes.data(), bytes.size(), warning);
        dust3d::MeshGenerator generator(snapshot.get());
        snapshot.release();
        generator.generate();
        std::unique_ptr<dust3d::Object> object(generator.takeObject());
        std::unique_ptr<dust3d::Snapshot> generated(generator.takeSnapshot());
        require(generator.isSuccessful() && object && generated, "Texture fixture generation must succeed");
        std::map<dust3d::Uuid, dust3d::UvAtlasComponent> components;
        dust3d::TextureBakeInputs inputs;
        for (const auto& entry : generated->components) {
            const dust3d::Uuid id(entry.first);
            const auto color = entry.second.find("color");
            if (color != entry.second.end())
                components[id].color = dust3d::Color(color->second);
            else
                components[id] = {};
            inputs.materials[id] = { 0.5, 0.25, 0.1 };
        }
        const auto atlas = dust3d::UvAtlasBuilder::build(*object, components);
        dust3d::TextureBakeOptions options;
        options.colorSize = options.normalSize = options.materialSize = 64;
        const auto first = dust3d::TextureBaker::bake(*object, atlas, inputs, options);
        const auto second = dust3d::TextureBaker::bake(*object, atlas, inputs, options);
        require(first.color.pixels == second.color.pixels && first.payloadBytes == second.payloadBytes, "Repeated real model bakes must be deterministic");
        require(first.tangents.size() == object->triangles.size(), "Real tangents must stay triangle aligned");
        size_t known = 0;
        for (size_t index = 0; index < first.tangents.size(); ++index) {
            const auto& tangent = first.tangents[index];
            if (!atlas.triangleUvKnown[index])
                require(!tangent.known, "Unmapped real geometry must not acquire fabricated tangents");
            if (tangent.known) {
                ++known;
                require(std::abs(tangent.direction.length() - 1) < 1e-9 && std::abs(tangent.handedness) == 1, "Real tangent frames must be finite and normalized");
            }
        }
        require(known > 0, "Real mapped geometry must resolve usable tangent frames");
        std::cout << name << ": " << known << " tangent frames, " << first.payloadBytes << " bake bytes\n";
    }
}
void boundaries()
{
    Fixture fixture;
    const auto payload = fixture.bake().payloadBytes;
    fixture.options.maximumPayloadBytes = payload;
    require(fixture.bake().payloadBytes == payload, "Exact payload budget must succeed");
    fixture.options.maximumPayloadBytes = payload - 1;
    rejects([&] { fixture.bake(); }, dust3d::TextureBakeErrorCode::limitExceeded);
    fixture.options.maximumPayloadBytes = 0;
    std::atomic_bool cancelled(true);
    fixture.options.cancellation = &cancelled;
    rejects([&] { fixture.bake(); }, dust3d::TextureBakeErrorCode::cancelled);
    fixture.options.cancellation = nullptr;
    fixture.options.colorSize = 0;
    rejects([&] { fixture.bake(); }, dust3d::TextureBakeErrorCode::invalidInput);
    fixture.options.colorSize = 8;
    fixture.atlas.triangleUvKnown.pop_back();
    rejects([&] { fixture.bake(); }, dust3d::TextureBakeErrorCode::invalidInput);
    fixture.atlas.triangleUvKnown.push_back(1);
    fixture.object.vertices[0] = { std::numeric_limits<double>::infinity(), 0, 0 };
    rejects([&] { fixture.bake(); }, dust3d::TextureBakeErrorCode::invalidInput);
}
}
int main(int argc, char* argv[])
{
    try {
        solidAndOwnership();
        materialsAndTransparency();
        imageOrientation();
        boundaries();
        surfaceDetails();
        smallestMapCountsOnlyProducedMaps();
        obliqueFoldGutterKeepsTheNearestRasterSeed();
        malformedSurfaceInputs();
        gradientQuantization();
        fractionalSubTexelGradients();
        fractionalMultiTexelSources();
        imageChartSourceTexelBoundaries();
        fractionalColorBoundsSeedDilationAtTheDrawEdge();
        fractionalMaterialBoundsSeedDilationAtTheDrawEdge();
        overlappingChartPaddingUsesSourceOver();
        imageChartPaddedScale();
        magnifiedImageChartUsesDirectSampling();
        clippedColorChartOrigins();
        sourceLessSeamsIgnoreSurfaceDetails();
        sourceLessSeamsIgnoreMaterials();
        unsafeProceduralCoordinates();
        unsafeFoldGrid();
        invalidInputFamilies();
        invalidFoldFamilies();
        cancellationAfterValidation();
        denseSurfaceWork();
        inactiveSurfaceIndexing();
        serializedFoldNormals();
        mandatoryBudgetBeforeSurfacePreparation();
        resolvedChartSources();
        subTexelCharts();
        materialActivationCancellation();
        normalBudgetBeforeSurfaceWorkspace();
        degenerateNormalWitnessRun();
        chartNormalCancellation();
        rowEventCancellation();
        foldConstructionCancellation();
        patternConstructionCancellation();
        constructionCheckpointCompatibility();
        foldEvaluationCancellation();
        require(argc == 2, "Expected fixture directory");
        generatedFixtures(argv[1]);
        std::cout << "Texture bake contracts passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
