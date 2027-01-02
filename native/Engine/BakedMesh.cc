// SPDX-License-Identifier: MIT
#include "BakedMesh.h"
#include "GenerationPipeline.h"
#include "TextureLevelSpacing.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <dust3d/uv/source_texture_baker.h>
#include <limits>
#include <locale>
#include <sstream>

namespace dust3d {
namespace native {
    namespace {
        constexpr size_t maximumBytes = 268435456;
        [[noreturn]] void invalid(const char* cause) { throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, cause); }
        [[noreturn]] void limit(const char* cause) { throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, cause); }
        uint32_t pngInteger(const uint8_t* bytes)
        {
            return (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) | (uint32_t(bytes[2]) << 8) | bytes[3];
        }
        TextureImageRaster pngRaster(const uint8_t* data, size_t size, const TextureImageView& image)
        {
            constexpr uint8_t signature[] { 137, 80, 78, 71, 13, 10, 26, 10 };
            if (size < 33 || std::memcmp(data, signature, sizeof(signature)) || pngInteger(data + 8) != 13
                || std::memcmp(data + 12, "IHDR", 4) || pngInteger(data + 16) != image.width
                || pngInteger(data + 20) != image.height
                || data[26] != 0 || data[27] != 0 || data[28] > 1)
                return TextureImageRaster::decoded;
            const auto depth = data[24];
            const auto colorType = data[25];
            const bool packedIndexed = (depth == 1 || depth == 2 || depth == 4) && (colorType == 0 || colorType == 3);
            const bool wideColorKey = depth == 16 && (colorType == 0 || colorType == 2);
            if (depth != 8 && !packedIndexed && !wideColorKey)
                return TextureImageRaster::decoded;
            size_t paletteSize = 0;
            bool keyed = false;
            // PNG requires the transparency key to precede the first image data chunk.
            for (size_t offset = 33; size - offset >= 12;) {
                const auto length = pngInteger(data + offset);
                if (length > size - offset - 12)
                    break;
                const auto* kind = data + offset + 4;
                if (!std::memcmp(kind, "IDAT", 4)) {
                    if (wideColorKey)
                        return keyed ? TextureImageRaster::alphaComposite : TextureImageRaster::decoded;
                    switch (colorType) {
                    case 0:
                        return keyed        ? TextureImageRaster::indexedAlpha
                            : packedIndexed ? TextureImageRaster::indexed
                                            : TextureImageRaster::decoded;
                    case 2:
                        return keyed ? TextureImageRaster::alphaComposite : TextureImageRaster::rgb32;
                    case 3:
                        if (paletteSize)
                            return keyed ? TextureImageRaster::indexedAlpha : TextureImageRaster::indexed;
                        return TextureImageRaster::decoded;
                    case 4:
                    case 6:
                        return TextureImageRaster::alphaComposite;
                    default:
                        return TextureImageRaster::decoded;
                    }
                }
                if (!std::memcmp(kind, "IEND", 4) || !std::memcmp(kind, "IHDR", 4))
                    break;
                if (colorType == 3 && !std::memcmp(kind, "PLTE", 4)) {
                    if (paletteSize || length == 0 || length % 3 || length > (1u << depth) * 3)
                        break;
                    paletteSize = length / 3;
                }
                if (!std::memcmp(kind, "tRNS", 4)) {
                    const bool validKey = (colorType == 0 && length == 2) || (colorType == 2 && length == 6)
                        || (colorType == 3 && length > 0 && length <= paletteSize);
                    if (keyed || !validKey)
                        break;
                    keyed = true;
                }
                offset += size_t(length) + 12;
            }
            return TextureImageRaster::decoded;
        }
        size_t dimension(size_t value, size_t fallback)
        {
            if (value > 8192)
                invalid("Bake dimensions must be from 1 to 8192, or zero for defaults.");
            return value ? value : fallback;
        }
        double scalar(const std::map<std::string, std::string>& attributes, const char* key, double fallback, double minimum, double maximum)
        {
            const auto& text = String::valueOrEmpty(attributes, key);
            if (text.empty())
                return fallback;
            auto normalized = text;
            std::replace(normalized.begin(), normalized.end(), ',', '.');
            std::istringstream input(normalized);
            input.imbue(std::locale::classic());
            double value = 0;
            input >> value;
            if (!input || !std::isfinite(value) || value < minimum || value > maximum)
                throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, std::string("Invalid bake scalar: ") + key);
            input >> std::ws;
            if (!input.eof())
                throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, std::string("Trailing data in bake scalar: ") + key);
            return value;
        }
    }

    BakedMeshData::BakedMeshData(const Dust3DBakeOptions& options, const size_t* premultipliedIndices, size_t premultipliedCount, size_t maximumLevels)
        : m_options(options)
        , m_maximumLevels(maximumLevels)
    {
        if (maximumLevels < 1 || maximumLevels > 14)
            invalid("Bake mip level limit must be in 1..14.");
        if (options.struct_size != sizeof(options))
            invalid("Baking requires correctly sized options.");
        if (options.maximum_uv_payload_bytes > maximumBytes || options.maximum_bake_payload_bytes > maximumBytes)
            limit("Bake and UV payload budgets must not exceed 256 MiB.");
        m_options.maximum_uv_payload_bytes = options.maximum_uv_payload_bytes ? options.maximum_uv_payload_bytes : DUST3D_DEFAULT_UV_PAYLOAD_BYTES;
        m_options.maximum_bake_payload_bytes = options.maximum_bake_payload_bytes ? options.maximum_bake_payload_bytes : maximumBytes;
        m_options.atlas_texture_size = dimension(options.atlas_texture_size, 4096);
        m_options.color_size = dimension(options.color_size, 4096);
        m_options.normal_size = dimension(options.normal_size, 2048);
        m_options.material_size = dimension(options.material_size, 1024);
        m_options.maximum_spatial_grid_entries = options.maximum_spatial_grid_entries ? options.maximum_spatial_grid_entries : 1000000;
        if (m_options.maximum_spatial_grid_entries > 16000000)
            invalid("The bake spatial grid limit must not exceed sixteen million entries.");
        if (options.image_count > 10000 || (options.image_count && !options.images))
            invalid("Baking requires at most 10000 image descriptors and a valid descriptor buffer.");
        if (premultipliedCount > options.image_count || (premultipliedCount && !premultipliedIndices))
            invalid("Invalid premultiplied FBX image index buffer.");
        for (size_t index = 0; index < premultipliedCount; ++index) {
            if (premultipliedIndices[index] >= options.image_count || (index && premultipliedIndices[index] <= premultipliedIndices[index - 1]))
                invalid("Premultiplied FBX image indices must be strictly increasing and in range.");
        }
        size_t nextPremultiplied = 0;
        size_t remainingPremultipliedBytes = maximumBytes;
        checkCancellation(options.cancellation);
        for (size_t index = 0; index < options.image_count; ++index) {
            checkCancellation(options.cancellation);
            const auto& image = options.images[index];
            if (!std::memchr(image.image_id, 0, sizeof(image.image_id)))
                invalid("A bake image identity must be terminated within its fixed buffer.");
            const Uuid identity(image.image_id);
            if (identity.isNull() || image.width == 0 || image.height == 0 || image.width > 8192 || image.height > 8192 || !image.pixels)
                invalid("A bake image requires a non-null identity, pixels and dimensions from 1 to 8192.");
            const auto rowBytes = image.width * 4;
            if (image.row_stride < rowBytes || image.byte_count < rowBytes || (image.height > 1 && image.row_stride > (image.byte_count - rowBytes) / (image.height - 1)))
                invalid("A bake image stride/span does not cover its readable RGBA8 rows.");
            if (!m_images.emplace(identity, UvAtlasImage { identity, image.width, image.height }).second)
                invalid("Bake image identities must be unique, including engine aliases.");
            TextureImageView view { image.width, image.height, image.row_stride, image.byte_count, image.pixels };
            if (nextPremultiplied < premultipliedCount && index == premultipliedIndices[nextPremultiplied]) {
                const auto bytes = rowBytes * image.height;
                if (bytes > remainingPremultipliedBytes)
                    limit("Premultiplied FBX image rows exceed 256 MiB.");
                remainingPremultipliedBytes -= bytes;
                for (size_t y = 0; y < image.height; ++y) {
                    checkCancellation(options.cancellation);
                    const auto* row = image.pixels + y * image.row_stride;
                    for (size_t x = 0; x < rowBytes; x += 4) {
                        if (std::max({ row[x], row[x + 1], row[x + 2] }) > row[x + 3])
                            invalid("Premultiplied FBX image RGB must not exceed alpha.");
                    }
                }
                view.raster = TextureImageRaster::premultiplied;
                ++nextPremultiplied;
            }
            m_pixels.emplace(identity, view);
        }
        // No caller descriptor array is needed after its views have been copied.
        m_options.images = nullptr;
        m_options.image_count = 0;
    }

    void BakedMeshData::item(std::string_view type, std::string_view name, const uint8_t* data, size_t size) noexcept
    {
        if (m_imageMetadataFailure || m_pixels.empty() || type != "asset" || name.substr(0, 7) != "images/")
            return;
        const auto tail = name.substr(7);
        const auto key = tail.substr(0, tail.find_first_of("/."));
        if (key.size() != 36 && key.size() != 38)
            return;
        try {
            const Uuid identity { std::string(key) };
            const auto image = m_pixels.find(identity);
            if (image == m_pixels.end() || image->second.raster == TextureImageRaster::premultiplied)
                return;
            auto [mode, inserted] = m_archiveImageModes.emplace(identity, TextureImageRaster::decoded);
            mode->second = inserted ? pngRaster(data, size, image->second) : TextureImageRaster::decoded;
        } catch (...) {
            // The archive observer is noexcept. Report the original cause when resolving the bake.
            m_imageMetadataFailure = std::current_exception();
        }
    }

    TextureBakeInputs BakedMeshData::resolvedInputs(const Snapshot& snapshot) const
    {
        if (m_imageMetadataFailure)
            std::rethrow_exception(m_imageMetadataFailure);
        TextureBakeInputs result;
        result.images = m_pixels;
        for (const auto& [identity, raster] : m_archiveImageModes)
            result.images.at(identity).raster = raster;
        std::map<Uuid, std::map<std::string, std::string>> definitions;
        for (const auto& [key, attributes] : snapshot.components) {
            checkCancellation(cancellation());
            const Uuid identity(key);
            if (identity.isNull())
                continue;
            // Editing labels and dirty flags do not affect generated pixels. Keep
            // conflicting source definitions explicit instead of picking an alias.
            std::map<std::string, std::string> visual;
            for (const auto* field : { "linkDataType", "linkData", "wrap", "wrapPattern", "wrapPatternColor", "wrapPatternScale", "wrapBelly", "wrapWrinkles", "__wrapFolds" }) {
                const auto value = String::valueOrEmpty(attributes, field);
                if (!value.empty())
                    visual[field] = value;
            }
            const auto [found, inserted] = definitions.emplace(identity, visual);
            if (!inserted && found->second != visual)
                throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Aliased bake components contain conflicting definitions.");
            const auto part = snapshot.parts.find(String::valueOrEmpty(attributes, "linkData"));
            if (String::valueOrEmpty(attributes, "linkDataType") == "partId" && part != snapshot.parts.end())
                result.materials[identity] = { scalar(part->second, "metallic", 0, 0, 1), scalar(part->second, "roughness", 1, 0, 1), scalar(part->second, "emissive", 0, 0, 2) };
            if (String::valueOrEmpty(attributes, "wrap").empty())
                continue;
            auto& surface = result.surfaces[identity];
            const auto patternName = String::valueOrEmpty(attributes, "wrapPattern");
            const auto type = SurfacePattern::typeFromString(patternName);
            if (type == SurfacePattern::Type::None && !patternName.empty() && patternName != "None")
                throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "The bake surface pattern is not supported.");
            if (type != SurfacePattern::Type::None) {
                SurfacePattern::Settings pattern;
                pattern.type = type;
                pattern.baseColor = normalizedUvColor(String::valueOrEmpty(attributes, "color"));
                const auto ink = String::valueOrEmpty(attributes, "wrapPatternColor");
                pattern.patternColor = ink.empty() ? SurfacePattern::defaultPatternColor(pattern.baseColor) : normalizedUvColor(ink);
                pattern.scale = std::max(0.005, scalar(attributes, "wrapPatternScale", 0.06, 0, std::numeric_limits<float>::max()));
                pattern.belly = scalar(attributes, "wrapBelly", 0, 0, 1);
                pattern.seed = SurfacePattern::seedFromString(key);
                surface.pattern = pattern;
            }
            surface.wrinkleStrength = scalar(attributes, "wrapWrinkles", 0, 0, 1);
            surface.folds = ClothFolds::deserialize(String::valueOrEmpty(attributes, "__wrapFolds"));
        }
        return result;
    }

    void BakedMeshData::validateVisuals(const Snapshot& snapshot) const
    {
        validateUvVisuals(snapshot, m_images);
        (void)resolvedInputs(snapshot);
    }

    TextureBakeOptions BakedMeshData::bakeOptions() const
    {
        TextureBakeOptions options;
        options.colorSize = m_options.color_size;
        options.normalSize = m_options.normal_size;
        options.materialSize = m_options.material_size;
        options.maximumSpatialGridEntries = m_options.maximum_spatial_grid_entries;
        options.cancellation = cancellation() ? &cancellation()->cancelled : nullptr;
        return options;
    }

    float BakedMeshData::chartSpacing(const Object& object, const Snapshot& snapshot, const UvAtlas& unspaced) const
    {
        if (m_maximumLevels <= 1)
            return ChartPacker::defaultPadding;
        const auto smallestMap = TextureBaker::smallestMapSize(object, unspaced, resolvedInputs(snapshot), bakeOptions());
        return textureLevelSpacing(unspaced.layouts, smallestMap, m_maximumLevels - 1);
    }

    void BakedMeshData::prepare(const Object& object, const Snapshot& snapshot, const UvAtlas& atlas)
    {
        checkCancellation(cancellation());
        const auto quota = m_options.maximum_bake_payload_bytes;
        if (m_originalIndices.size() > quota / sizeof(Dust3DTextureTangent))
            limit("The baked triangle tangent payload exceeds its configured budget.");
        const auto tangentBytes = m_originalIndices.size() * sizeof(Dust3DTextureTangent);
        const auto colorBytes = m_options.color_size * m_options.color_size * 4;
        if (colorBytes > quota - tangentBytes)
            limit("The mandatory baked color/tangent payload exceeds its configured budget.");
        if (object.triangles.size() > maximumBytes / sizeof(TextureTangent))
            limit("The temporary baker tangent payload exceeds its independent ceiling.");
        const auto temporaryTangents = object.triangles.size() * sizeof(TextureTangent);
        auto options = bakeOptions();
        options.maximumPayloadBytes = std::min(maximumBytes, quota - tangentBytes + temporaryTangents);
        auto result = TextureBaker::bake(object, atlas, resolvedInputs(snapshot), options);
        const auto pixelBytes = result.payloadBytes - temporaryTangents;
        if (pixelBytes > quota - tangentBytes)
            limit("The final baked map/tangent payload exceeds its configured budget.");
        size_t levelBytes = 0;
        if (const auto available = quota - tangentBytes - pixelBytes; m_maximumLevels > 1) {
            SourceTextureBakeOptions levelOptions;
            // The portable quota also counts level records, which this owner's pixel quota leaves out.
            levelOptions.maximumPayloadBytes = std::min(maximumBytes, available + levels.size() * m_maximumLevels * sizeof(TextureImage));
            levelOptions.cancellation = options.cancellation;
            auto built = SourceTextureBaker::buildLevels(atlas, result, levelOptions, m_maximumLevels);
            maximumSamplingLod = built.maximumSamplingLod;
            levels = { std::move(built.color), std::move(built.normal), std::move(built.metallic), std::move(built.roughness), std::move(built.emissive) };
            for (const auto& map : levels)
                for (const auto& image : map)
                    levelBytes += image.pixels.size();
            if (levelBytes > available)
                limit("The smaller texture levels exceed the configured bake budget.");
        }
        tangents.reserve(m_originalIndices.size());
        for (const auto index : m_originalIndices) {
            checkCancellation(cancellation());
            if (index >= result.tangents.size())
                throw DocumentError(DUST3D_STATUS_GENERATION_FAILED, "A retained bake triangle has no aligned tangent record.");
            const auto& source = result.tangents[index];
            Dust3DTextureTangent tangent {};
            for (size_t axis = 0; axis < 3; ++axis)
                tangent.direction[axis] = static_cast<float>(source.direction[axis]);
            tangent.handedness = static_cast<float>(source.handedness);
            tangent.known = source.known ? 1 : 0;
            tangents.push_back(tangent);
        }
        maps[0] = std::move(result.color);
        maps[1] = std::move(result.normal);
        maps[2] = std::move(result.metallic);
        maps[3] = std::move(result.roughness);
        maps[4] = std::move(result.emissive);
        payloadBytes = pixelBytes + levelBytes + tangentBytes;
        // Generated triangle ordinals and caller pixel views are call-local workspace.
        std::vector<size_t>().swap(m_originalIndices);
        m_pixels.clear();
        m_archiveImageModes.clear();
        m_options.cancellation = nullptr;
    }
}
}

static Dust3DBakedMesh* loadBakedMesh(const uint8_t* bytes, size_t size, const Dust3DBakeOptions* options, size_t maximumLevels, Dust3DError* error)
{
    using namespace dust3d::native;
    setError(error, DUST3D_STATUS_OK, "");
    try {
        if (!options)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Baking requires explicit options.");
        if (options->struct_size != sizeof(Dust3DBakeOptions))
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Baking requires correctly sized options.");
        auto owner = std::make_unique<Dust3DBakedMesh>();
        owner->data = std::make_unique<BakedMeshData>(*options, nullptr, 0, maximumLevels);
        std::lock_guard<std::mutex> lock(engineMutex());
        checkCancellation(options->cancellation);
        std::string warning;
        auto snapshot = readDocument(bytes, size, warning, owner->data.get());
        owner->data->validateVisuals(*snapshot);
        owner->uvs = std::make_unique<Dust3DUvMesh>();
        owner->uvs->metadata = std::make_unique<UvMetadata>(*snapshot, owner->data->uvBudget());
        GenerationOutputs outputs;
        outputs.uvs = owner->uvs->metadata.get();
        outputs.baked = owner->data.get();
        outputs.images = &owner->data->images();
        outputs.textureSize = owner->data->textureSize();
        owner->uvs->geometry = generateMesh(std::move(snapshot), warning, nullptr, nullptr, nullptr, outputs);
        return owner.release();
    } catch (const DocumentError& cause) {
        setError(error, cause.status(), cause.what());
    } catch (const dust3d::TextureBakeError& cause) {
        const auto status = cause.code() == dust3d::TextureBakeErrorCode::cancelled ? DUST3D_STATUS_CANCELLED
            : cause.code() == dust3d::TextureBakeErrorCode::limitExceeded           ? DUST3D_STATUS_LIMIT_EXCEEDED
            : cause.code() == dust3d::TextureBakeErrorCode::invalidInput            ? DUST3D_STATUS_INVALID_DOCUMENT
                                                                                    : DUST3D_STATUS_GENERATION_FAILED;
        setError(error, status, cause.what());
    } catch (const dust3d::UvAtlasError& cause) {
        const auto status = cause.code() == dust3d::UvAtlasErrorCode::limitExceeded ? DUST3D_STATUS_LIMIT_EXCEEDED
            : cause.code() == dust3d::UvAtlasErrorCode::invalidInput                ? DUST3D_STATUS_INVALID_DOCUMENT
                                                                                    : DUST3D_STATUS_GENERATION_FAILED;
        setError(error, status, cause.what());
    } catch (const std::bad_alloc& cause) {
        setError(error, DUST3D_STATUS_LIMIT_EXCEEDED, cause.what());
    } catch (const std::exception& cause) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, cause.what());
    } catch (...) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, "Unknown native texture-bake failure.");
    }
    return nullptr;
}
Dust3DBakedMesh* dust3d_baked_mesh_load(const uint8_t* bytes, size_t size, const Dust3DBakeOptions* options, Dust3DError* error)
{
    return loadBakedMesh(bytes, size, options, 1, error);
}
Dust3DBakedMesh* dust3d_baked_mesh_load_with_mips(const uint8_t* bytes, size_t size, const Dust3DBakeMipOptions* options, Dust3DError* error)
{
    if (!options || options->struct_size != sizeof(*options)) {
        dust3d::native::setError(error, DUST3D_STATUS_INVALID_DOCUMENT, "Mip baking requires correctly sized options.");
        return nullptr;
    }
    return loadBakedMesh(bytes, size, &options->bake, options->maximum_levels ? options->maximum_levels : 14, error);
}
void dust3d_baked_mesh_destroy(Dust3DBakedMesh* mesh) { delete mesh; }
const Dust3DUvMesh* dust3d_baked_mesh_uvs(const Dust3DBakedMesh* mesh) { return mesh ? mesh->uvs.get() : nullptr; }
Dust3DTextureView dust3d_baked_mesh_texture(const Dust3DBakedMesh* mesh, uint32_t map)
{
    const auto index = map;
    if (!mesh || index >= 5 || !mesh->data->maps[index])
        return {};
    const auto& image = *mesh->data->maps[index];
    return { image.width, image.height, image.width * 4, image.pixels.size(), image.pixels.data() };
}
const Dust3DTextureTangent* dust3d_baked_mesh_tangents(const Dust3DBakedMesh* mesh) { return mesh && !mesh->data->tangents.empty() ? mesh->data->tangents.data() : nullptr; }
size_t dust3d_baked_mesh_tangent_count(const Dust3DBakedMesh* mesh) { return mesh ? mesh->data->tangents.size() : 0; }
size_t dust3d_baked_mesh_payload_bytes(const Dust3DBakedMesh* mesh) { return mesh ? mesh->data->payloadBytes : 0; }
double dust3d_baked_mesh_maximum_sampling_lod(const Dust3DBakedMesh* mesh) { return mesh ? mesh->data->maximumSamplingLod : 0; }
size_t dust3d_baked_mesh_texture_level_count(const Dust3DBakedMesh* mesh, uint32_t map)
{
    return mesh && map < mesh->data->maps.size() && mesh->data->maps[map] ? 1 + mesh->data->levels[map].size() : 0;
}
Dust3DTextureView dust3d_baked_mesh_texture_level(const Dust3DBakedMesh* mesh, uint32_t map, size_t level)
{
    if (level >= dust3d_baked_mesh_texture_level_count(mesh, map))
        return {};
    if (!level)
        return dust3d_baked_mesh_texture(mesh, map);
    const auto& image = mesh->data->levels[map][level - 1];
    return { image.width, image.height, image.width * 4, image.pixels.size(), image.pixels.data() };
}
