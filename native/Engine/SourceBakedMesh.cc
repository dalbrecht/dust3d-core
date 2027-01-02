// SPDX-License-Identifier: MIT
#include "SourceBakedMesh.h"
#include "GenerationPipeline.h"
#include "ImportedModels.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <dust3d/uv/texture_baker_internal.h>
#include <limits>
#include <set>
namespace dust3d {
namespace native {
    namespace {
        constexpr size_t maximumBytes = 256 * 1024 * 1024;
        [[noreturn]] void invalid(const char* cause) { throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, cause); }
        [[noreturn]] void limit(const char* cause) { throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, cause); }
        void charge(RetainedPayloadBudget& budget, size_t count, size_t width = 1)
        {
            if (!budget.tryAdd(count, width))
                limit("Source bake retained output exceeds its aggregate quota.");
        }
        size_t quota(size_t value, size_t fallback)
        {
            if (value > maximumBytes)
                limit("Source bake payload quotas cannot exceed 256 MiB.");
            return value ? value : fallback;
        }
        TextureImageView view(const Dust3DTextureView& image)
        {
            if (!image.width || !image.height || image.width > 8192 || image.height > 8192 || !image.pixels)
                invalid("A source bake image requires pixels and dimensions in 1..8192.");
            const size_t row = image.width * 4;
            if (image.row_stride < row || image.byte_count < row || (image.height > 1 && image.row_stride > (image.byte_count - row) / (image.height - 1)))
                invalid("A source bake image stride/span is truncated or overflows.");
            return { image.width, image.height, image.row_stride, image.byte_count, image.pixels };
        }
        ColorTextureWrap wrapping(uint32_t value)
        {
            switch (value) {
            case 10497:
                return ColorTextureWrap::repeatTexture;
            case 33648:
                return ColorTextureWrap::mirroredRepeat;
            case 33071:
                return ColorTextureWrap::clampToEdge;
            default:
                throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Unsupported imported texture wrapping mode.");
            }
        }
        ColorTextureMinificationFilter minification(uint32_t value)
        {
            switch (value) {
            case 9728:
                return ColorTextureMinificationFilter::nearest;
            case 9729:
                return ColorTextureMinificationFilter::linear;
            case 9984:
                return ColorTextureMinificationFilter::nearestMipmapNearest;
            case 9985:
                return ColorTextureMinificationFilter::linearMipmapNearest;
            case 9986:
                return ColorTextureMinificationFilter::nearestMipmapLinear;
            case 9987:
                return ColorTextureMinificationFilter::linearMipmapLinear;
            default:
                throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Unsupported imported texture minification filter.");
            }
        }
    }
    void populateProceduralSourceSubset(const Object& original, const std::vector<size_t>& retained, const ImportedSurfaceData& sources,
        Object& procedural, std::vector<size_t>& proceduralToRetained, const Dust3DCancellationToken* cancellation)
    {
        using TriangleKey = std::array<PositionKey, 3>;
        const bool indexed = !original.triangleProceduralUvs.empty();
        if (indexed && original.triangleProceduralUvs.size() != original.triangles.size())
            throw DocumentError(DUST3D_STATUS_GENERATION_FAILED, "Procedural UV ownership is not triangle aligned.");
        if (indexed) {
            procedural.proceduralGradientOrder = original.proceduralGradientOrder;
            procedural.proceduralComponentOrder = original.proceduralComponentOrder;
        }
        std::map<TriangleKey, std::set<Uuid>> allowed;
        std::set<TriangleKey> unknownOwners;
        std::map<size_t, size_t> indexedVertices;
        for (size_t index = 0; index < retained.size(); ++index) {
            checkCancellation(cancellation);
            if (sources.triangles().at(index).model_index != SIZE_MAX)
                continue;
            const size_t originalIndex = retained[index];
            const auto& face = original.triangles.at(originalIndex);
            std::array<size_t, 3> triangle;
            for (size_t corner = 0; corner < 3; ++corner) {
                const size_t sourceVertex = face.at(corner);
                const auto& position = original.vertices.at(sourceVertex);
                for (size_t axis = 0; axis < 3; ++axis) {
                    const double scaled = position[axis] * 100000;
                    const double bound = std::ldexp(1.0, std::numeric_limits<long>::digits);
                    if (!std::isfinite(position[axis]) || (!indexed && (!std::isfinite(scaled) || scaled < -bound || scaled >= bound)))
                        throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Procedural source bake positions exceed the UV key range.");
                }
                if (indexed) {
                    const auto inserted = indexedVertices.emplace(sourceVertex, procedural.vertices.size());
                    triangle[corner] = inserted.first->second;
                    if (inserted.second)
                        procedural.vertices.push_back(position);
                } else {
                    triangle[corner] = procedural.vertices.size();
                    procedural.vertices.push_back(position);
                }
            }
            const Uuid owner = indexed
                ? (original.triangleProceduralUvs[originalIndex] ? original.triangleProceduralUvs[originalIndex]->componentId : Uuid {})
                : (originalIndex < original.triangleComponentIds.size() ? original.triangleComponentIds[originalIndex] : Uuid {});
            if (indexed)
                procedural.triangleProceduralUvs.push_back(original.triangleProceduralUvs[originalIndex]);
            else {
                const TriangleKey key { PositionKey(procedural.vertices[triangle[0]]), PositionKey(procedural.vertices[triangle[1]]), PositionKey(procedural.vertices[triangle[2]]) };
                for (size_t rotation = 0; rotation < 3; ++rotation) {
                    TriangleKey rotated { key[rotation], key[(rotation + 1) % 3], key[(rotation + 2) % 3] };
                    if (!owner.isNull())
                        allowed[rotated].insert(owner);
                    else {
                        (void)allowed[rotated];
                        unknownOwners.insert(rotated);
                    }
                }
            }
            procedural.triangles.emplace_back(triangle.begin(), triangle.end());
            procedural.triangleComponentIds.push_back(owner);
            proceduralToRetained.push_back(index);
        }
        if (indexed)
            return;
        for (const auto& [component, mappings] : original.componentTriangleUvs)
            for (const auto& [key, uvs] : mappings) {
                checkCancellation(cancellation);
                const auto found = allowed.find(key);
                if (found != allowed.end() && (unknownOwners.count(key) || found->second.empty() || found->second.count(component)))
                    procedural.componentTriangleUvs[component].emplace(key, uvs);
            }
        for (const auto& [key, owner] : original.brokenTrianglesToComponentIdMap)
            if (allowed.count(key))
                procedural.brokenTrianglesToComponentIdMap.emplace(key, owner);
        for (const auto& seam : original.seamTriangleUvs) {
            decltype(original.seamTriangleUvs)::value_type filtered;
            for (const auto& key : seam.first)
                if (allowed.count(key))
                    filtered.first.insert(key);
            for (const auto& key : seam.second)
                if (allowed.count(key))
                    filtered.second.insert(key);
            if (!filtered.first.empty() || !filtered.second.empty())
                procedural.seamTriangleUvs.push_back(std::move(filtered));
        }
    }
    namespace {
        TextureImageView borrowed(const TextureImage& image)
        {
            return { image.width, image.height, image.width * 4, image.pixels.size(), image.pixels.data() };
        }
    }
    namespace {
        struct MipChartSpacing {
            float atlas = ChartPacker::defaultPadding;
            float procedural = ChartPacker::defaultPadding;
        };
        /// Choose the spacing for the most additional texture levels, up to the requested number, that
        /// costs each chart little resolution. The baker still proves every level on the final layout.
        MipChartSpacing mipChartSpacing(const Object& object, const UvAtlas& legacy, SourceUvAtlasOptions options,
            const SourceUvAtlas& unspaced, const std::vector<UvMapPacker::Layout>& proceduralCharts, size_t smallestMap, size_t additionalLevels)
        {
            constexpr double maximumLoss = 0.15;
            size_t atlasCharts = unspaced.legacyChart ? 1 : 0;
            // A level needs a texel center inside every chart, so a tiny chart rules levels out at any spacing.
            double smallestChart = 1;
            for (const auto& triangle : unspaced.triangles) {
                if (!triangle.importedChart)
                    continue;
                ++atlasCharts;
                smallestChart = std::min({ smallestChart, triangle.importedChart->width, triangle.importedChart->height });
            }
            if (unspaced.legacyChart) {
                const double region = std::min(unspaced.legacyChart->width, unspaced.legacyChart->height);
                for (const auto& chart : proceduralCharts)
                    smallestChart = std::min({ smallestChart, chart.width * region, chart.height * region });
            }
            // Each side needs one texel at the smallest level. Charts packed in rows lose this much of their width.
            const auto padding = [&](double texels, double size, size_t charts) -> std::optional<float> {
                if (charts < 2)
                    return ChartPacker::defaultPadding;
                const double fraction = (texels + 0.25) / size;
                if (fraction <= ChartPacker::defaultPadding)
                    return ChartPacker::defaultPadding;
                if (2 * fraction * std::sqrt(static_cast<double>(charts)) > maximumLoss || fraction > ChartPacker::maximumPadding)
                    return std::nullopt;
                return static_cast<float>(fraction);
            };
            for (size_t level = additionalLevels; level > 0; --level) {
                const double texels = std::ldexp(1.0, static_cast<int>(level));
                if (smallestChart * (1 - maximumLoss) * smallestMap < texels)
                    continue;
                const auto atlasPadding = padding(texels, static_cast<double>(smallestMap), atlasCharts);
                if (!atlasPadding)
                    continue;
                // The procedural region is scaled down inside the atlas, and its charts with it.
                double region = 1;
                if (unspaced.legacyChart) {
                    options.chartPadding = *atlasPadding;
                    const auto chart = *atlasPadding > ChartPacker::defaultPadding
                        ? SourceUvAtlasBuilder::build(object, legacy, options).legacyChart
                        : unspaced.legacyChart;
                    region = std::min(chart->width, chart->height);
                }
                const auto proceduralPadding = padding(texels, smallestMap * region, unspaced.legacyChart ? proceduralCharts.size() : 0);
                if (proceduralPadding)
                    return { *atlasPadding, *proceduralPadding };
            }
            return {};
        }
    }

    SourceBakedData::SourceBakedData(const Dust3DSourceBakeOptions& options, ImportedModels& imports, size_t maximumMipLevels, bool preserveVertexColors)
        : m_options(options)
        , m_maximumOutputBytes(quota(options.maximum_output_payload_bytes, maximumBytes))
        , m_maximumMipLevels(maximumMipLevels)
        , m_preserveVertexColors(preserveVertexColors)
        , m_imports(&imports)
    {
        if (maximumMipLevels < 1 || maximumMipLevels > 14)
            invalid("Source bake mip level limit must be in 1..14.");
        if (options.struct_size != sizeof(options))
            invalid("Source baking requires correctly sized options.");
        m_options.maximum_output_payload_bytes = m_maximumOutputBytes;
        m_options.maximum_sampler_payload_bytes = quota(options.maximum_sampler_payload_bytes, 64 * 1024 * 1024);
        m_options.maximum_atlas_payload_bytes = quota(options.maximum_atlas_payload_bytes, 64 * 1024 * 1024);
        m_options.maximum_chart_count = options.maximum_chart_count ? options.maximum_chart_count : 50000;
        m_options.maximum_raster_samples = options.maximum_raster_samples ? options.maximum_raster_samples : 250000000;
        if (m_options.maximum_chart_count > 100000 || m_options.maximum_raster_samples > 1000000000
            || options.model_image_count > 10000 || (options.model_image_count && !options.model_images))
            invalid("Source bake image/chart/work limits are invalid.");
        m_legacy = std::make_unique<BakedMeshData>(options.legacy);
        m_options.legacy = m_legacy->options();
        for (size_t index = 0; index < options.model_image_count; ++index) {
            checkCancellation(cancellation());
            const auto& image = options.model_images[index];
            if (!image.model_id || !image.model_id_length || image.model_id_length > 128 || std::memchr(image.model_id, 0, image.model_id_length))
                invalid("Source bake image model identities require 1..128 exact non-NUL bytes.");
            std::string identity(image.model_id, image.model_id_length);
            if (!m_modelImages.emplace(std::move(identity), view(image.image)).second)
                invalid("Source bake decoded model image identities must be unique.");
        }
        m_options.model_images = nullptr;
        m_options.model_image_count = 0;
    }
    Dust3DTextureView SourceBakedData::texture(uint32_t map) const
    {
        if (map >= maps.size() || !maps[map])
            return {};
        const auto& image = *maps[map];
        return { image.width, image.height, image.width * 4, image.pixels.size(), image.pixels.data() };
    }

    void SourceBakedData::validateVisuals(const Snapshot& snapshot) const
    {
        m_legacy->validateVisuals(snapshot);
    }
    void appendSourceMipFallbackWarning(std::string& warning, const char* diagnostic, RetainedPayloadBudget& output)
    {
        if (!diagnostic || !*diagnostic)
            return;
        const size_t previousCapacity = warning.capacity();
        const size_t additional = std::char_traits<char>::length(diagnostic) + (warning.empty() ? 0 : 1);
        if (additional > warning.max_size() - warning.size())
            limit("Source mip fallback diagnostic exceeds string capacity.");
        const size_t required = warning.size() + additional;
        if (required <= previousCapacity) {
            if (!warning.empty())
                warning += ' ';
            warning += diagnostic;
            return;
        }
        auto planned = output;
        charge(planned, required - previousCapacity);
        std::string combined = warning;
        combined.reserve(required);
        if (!combined.empty())
            combined += ' ';
        combined += diagnostic;
        charge(output, combined.capacity() - previousCapacity);
        warning.swap(combined);
    }

    void SourceBakedData::prepare(const Object& object, const Snapshot& snapshot, Dust3DMesh& geometry, const ImportedSurfaceData& sources)
    {
        checkCancellation(cancellation());
        const size_t count = m_originalIndices.size();
        if (sources.triangles().size() != count || geometry.vertices.size() != count * 3)
            throw DocumentError(DUST3D_STATUS_GENERATION_FAILED, "Source bake geometry and retained source records are not aligned.");
        RetainedPayloadBudget output(m_maximumOutputBytes);
        charge(output, sources.payloadBytes());
        charge(output, 1, sizeof(Dust3DSourceBakedMesh) + sizeof(SourceBakedData));
        charge(output, count, sizeof(Dust3DSourceBakedTriangle));
        triangles.reserve(count);
        charge(output, triangles.capacity() - count, sizeof(Dust3DSourceBakedTriangle));
        const size_t remaining = m_maximumOutputBytes - output.usedBytes();
        if (!remaining)
            limit("Source bake has no retained budget left for maps.");
        SourceTextureBakeInputs inputs;
        // Qt stores an imported model's texture as its component's color image, and a user can pick another.
        const auto componentImages = m_legacy->resolvedInputs(snapshot).images;
        std::vector<const TextureImageView*> overrides(sources.components().size());
        std::vector<std::string> overrideKeys(overrides.size());
        for (size_t index = 0; index < overrides.size(); ++index) {
            const auto component = snapshot.components.find(sources.components()[index].identity);
            const Uuid image(component == snapshot.components.end() ? std::string() : String::valueOrEmpty(component->second, "colorImageId"));
            if (image.isNull())
                continue;
            const auto found = componentImages.find(image);
            if (found == componentImages.end())
                throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "An imported part's color image has no decoded RGBA image.");
            overrides[index] = &found->second;
            overrideKeys[index] = image.toString();
        }
        // The override needs authored UVs. Triangles without them keep the model's own material.
        const auto overrideOf = [&](const Dust3DImportedSurfaceTriangle& triangle) {
            const bool canOverride = triangle.model_index != SIZE_MAX && triangle.component_index != SIZE_MAX && triangle.uv_known;
            return canOverride && overrides[triangle.component_index] ? triangle.component_index : SIZE_MAX;
        };
        const auto materialKey = [&](size_t model, size_t component) {
            const auto& identity = sources.models().at(model);
            return component == SIZE_MAX ? identity : identity + '\n' + overrideKeys[component];
        };
        struct UsedMaterial {
            size_t model;
            size_t component;
        };
        std::map<size_t, SourceColorEncoding> used;
        std::map<std::string, UsedMaterial> usedMaterials;
        for (const auto& triangle : sources.triangles()) {
            checkCancellation(cancellation());
            if (triangle.model_index != SIZE_MAX) {
                const auto component = overrideOf(triangle);
                usedMaterials.try_emplace(materialKey(triangle.model_index, component), UsedMaterial { triangle.model_index, component });
                const auto encoding = triangle.color_encoding == DUST3D_SURFACE_COLOR_LINEAR ? SourceColorEncoding::linear : SourceColorEncoding::srgb;
                const auto [found, inserted] = used.emplace(triangle.model_index, encoding);
                if (!inserted && found->second != encoding)
                    throw DocumentError(DUST3D_STATUS_GENERATION_FAILED, "A generated model has inconsistent source color encoding.");
            }
        }
        auto assets = m_imports->takeAssets();
        for (const auto& [identity, pixels] : m_modelImages) {
            (void)pixels;
            const auto found = assets.find(identity);
            if (found == assets.end() || !found->second.image)
                throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Decoded source image has no exact textured model owner.");
        }
        std::map<std::string, ColorTextureSampler> samplers;
        size_t samplerBytes = 0;
        for (const auto& [key, source] : usedMaterials) {
            checkCancellation(cancellation());
            const auto& identity = sources.models().at(source.model);
            const auto* override = source.component == SIZE_MAX ? nullptr : overrides[source.component];
            const auto& asset = assets.at(identity);
            SourceTextureMaterial material;
            // Like Qt, a component image replaces the model's color instead of tinting it.
            if (!override)
                material.baseColor = asset.baseColor;
            material.metallic = asset.metallic;
            material.roughness = asset.roughness;
            material.emissive = asset.emissive;
            material.policy = { asset.alphaMode == GlbAlphaMode::Opaque ? SourceTextureAlphaMode::opaque : asset.alphaMode == GlbAlphaMode::Mask ? SourceTextureAlphaMode::mask
                                                                                                                                                 : SourceTextureAlphaMode::blend,
                asset.alphaCutoff, asset.isDoubleSided };
            material.vertexColorEncoding = used.at(source.model);
            if (asset.image || override) {
                const auto pixels = m_modelImages.find(identity);
                if (!override && pixels == m_modelImages.end())
                    throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "A textured imported model has no resolved decoded RGBA image.");
                ColorTextureSamplingOptions sampling;
                if (asset.sampler) {
                    sampling.wrapS = wrapping(asset.sampler->wrapS);
                    sampling.wrapT = wrapping(asset.sampler->wrapT);
                    if (asset.sampler->magnification) {
                        if (*asset.sampler->magnification != 9728 && *asset.sampler->magnification != 9729)
                            throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Unsupported imported magnification filter.");
                        sampling.magnification = *asset.sampler->magnification == 9728 ? ColorTextureMagnificationFilter::nearest : ColorTextureMagnificationFilter::linear;
                    }
                    if (asset.sampler->minification)
                        sampling.minification = minification(*asset.sampler->minification);
                }
                const size_t available = m_options.maximum_sampler_payload_bytes - samplerBytes;
                if (!available)
                    limit("Source bake sampler payload quota is exhausted.");
                sampling.maximumPayloadBytes = available;
                sampling.cancellation = cancellation() ? &cancellation()->cancelled : nullptr;
                auto sampler = ColorTextureSampler::create(override ? *override : pixels->second, sampling);
                samplerBytes += sampler.payloadBytes();
                auto inserted = samplers.emplace(key, std::move(sampler));
                material.colorTexture = &inserted.first->second;
            }
            inputs.materials.emplace(key, material);
        }
        Object filtered;
        filtered.triangleCornerUvs.resize(count);
        for (size_t index = 0; index < count; ++index) {
            checkCancellation(cancellation());
            const auto& source = sources.triangles()[index];
            const auto overrideComponent = overrideOf(source);
            filtered.triangleModelKeys.push_back(source.model_index == SIZE_MAX ? "" : materialKey(source.model_index, overrideComponent));
            filtered.triangleComponentKeys.push_back(source.component_index == SIZE_MAX ? "" : sources.components().at(source.component_index).identity);
            if (source.uv_known) {
                std::array<Vector2, 3> uvs;
                for (size_t corner = 0; corner < 3; ++corner)
                    uvs[corner] = { source.uv[corner][0], source.uv[corner][1] };
                filtered.triangleCornerUvs[index] = uvs;
            }
            std::array<Color, 3> colors;
            for (size_t corner = 0; corner < 3; ++corner) {
                const auto& vertex = geometry.vertices[index * 3 + corner];
                filtered.vertices.emplace_back(vertex.position[0], vertex.position[1], vertex.position[2]);
                colors[corner] = { source.color[corner][0], source.color[corner][1], source.color[corner][2], source.color[corner][3] };
            }
            filtered.triangles.push_back({ index * 3, index * 3 + 1, index * 3 + 2 });
            if (overrideComponent != SIZE_MAX)
                colors.fill(Color(1, 1, 1));
            inputs.triangleColors.push_back(colors);
        }
        Object procedural;
        std::vector<size_t> proceduralToRetained;
        populateProceduralSourceSubset(object, m_originalIndices, sources, procedural, proceduralToRetained, cancellation());
        UvAtlas legacy;
        legacy.triangleUvs.resize(count);
        legacy.triangleUvKnown.resize(count);
        std::optional<TextureBakeResult> legacyBake;
        UvAtlas proceduralAtlas;
        const auto layOutProcedural = [&](float padding) {
            if (procedural.triangles.empty())
                return;
            UvAtlasOptions atlasOptions;
            atlasOptions.textureSize = m_options.legacy.atlas_texture_size;
            atlasOptions.maximumPayloadBytes = m_options.legacy.maximum_uv_payload_bytes;
            atlasOptions.chartPadding = padding;
            proceduralAtlas = UvAtlasBuilder::build(procedural, resolvedUvComponents(snapshot, m_legacy->images()), atlasOptions);
            legacy.packedTextureSize = proceduralAtlas.packedTextureSize;
            for (size_t index = 0; index < proceduralToRetained.size(); ++index) {
                legacy.triangleUvs[proceduralToRetained[index]] = proceduralAtlas.triangleUvs[index];
                legacy.triangleUvKnown[proceduralToRetained[index]] = proceduralAtlas.triangleUvKnown[index];
            }
        };
        TextureBakeOptions proceduralOptions;
        proceduralOptions.colorSize = m_options.legacy.color_size;
        proceduralOptions.normalSize = m_options.legacy.normal_size;
        proceduralOptions.materialSize = m_options.legacy.material_size;
        proceduralOptions.maximumSpatialGridEntries = m_options.legacy.maximum_spatial_grid_entries;
        proceduralOptions.maximumPayloadBytes = m_options.legacy.maximum_bake_payload_bytes;
        proceduralOptions.cancellation = cancellation() ? &cancellation()->cancelled : nullptr;
        SourceUvAtlasOptions atlasOptions;
        atlasOptions.textureSize = m_options.legacy.atlas_texture_size;
        atlasOptions.maximumPayloadBytes = m_options.maximum_atlas_payload_bytes;
        atlasOptions.maximumChartCount = m_options.maximum_chart_count;
        atlasOptions.cancellation = cancellation() ? &cancellation()->cancelled : nullptr;
        layOutProcedural(ChartPacker::defaultPadding);
        auto atlas = SourceUvAtlasBuilder::build(filtered, legacy, atlasOptions);
        if (m_maximumMipLevels > 1) {
            // Color and material maps always exist here. Only some documents have a normal map.
            size_t smallestMap = std::min(m_options.legacy.color_size, m_options.legacy.material_size);
            if (atlas.legacyChart)
                smallestMap = std::min(smallestMap, TextureBaker::smallestMapSize(procedural, proceduralAtlas, m_legacy->resolvedInputs(snapshot), proceduralOptions));
            const auto spacing = mipChartSpacing(filtered, legacy, atlasOptions, atlas, proceduralAtlas.layouts, smallestMap, m_maximumMipLevels - 1);
            if (spacing.procedural > ChartPacker::defaultPadding)
                layOutProcedural(spacing.procedural);
            if (spacing.atlas > ChartPacker::defaultPadding || spacing.procedural > ChartPacker::defaultPadding) {
                atlasOptions.chartPadding = spacing.atlas;
                atlas = SourceUvAtlasBuilder::build(filtered, legacy, atlasOptions);
            }
        }
        if (!procedural.triangles.empty()) {
            if (std::any_of(proceduralAtlas.triangleUvKnown.begin(), proceduralAtlas.triangleUvKnown.end(), [](uint8_t known) { return known != 0; })) {
                legacyBake = TextureBaker::bake(procedural, proceduralAtlas, m_legacy->resolvedInputs(snapshot), proceduralOptions);
                inputs.legacy.color = borrowed(legacyBake->color);
                if (legacyBake->normal)
                    inputs.legacy.normal = borrowed(*legacyBake->normal);
                if (legacyBake->metallic)
                    inputs.legacy.metallic = borrowed(*legacyBake->metallic);
                if (legacyBake->roughness)
                    inputs.legacy.roughness = borrowed(*legacyBake->roughness);
                if (legacyBake->emissive)
                    inputs.legacy.emissive = borrowed(*legacyBake->emissive);
            }
            if (m_maximumMipLevels > 1)
                legacy.layouts = std::move(proceduralAtlas.layouts);
        }
        SourceTextureBakeOptions bakeOptions;
        bakeOptions.colorSize = m_options.legacy.color_size;
        bakeOptions.materialSize = m_options.legacy.material_size;
        bakeOptions.normalSize = m_options.legacy.normal_size;
        bakeOptions.maximumChartCount = m_options.maximum_chart_count;
        bakeOptions.maximumRasterSamples = m_options.maximum_raster_samples;
        bakeOptions.cancellation = atlasOptions.cancellation;
        RetainedPayloadBudget plannedMaps(remaining);
        charge(plannedMaps, bakeOptions.colorSize * bakeOptions.colorSize, 4);
        charge(plannedMaps, bakeOptions.materialSize * bakeOptions.materialSize, 12);
        if (inputs.legacy.normal)
            charge(plannedMaps, bakeOptions.normalSize * bakeOptions.normalSize, 4);
        // C++ policies are temporary workspace; account actual final pixel capacities
        // against the native aggregate instead of guessing STL growth behavior.
        bakeOptions.maximumPayloadBytes = maximumBytes;
        SourceTextureBakeResult result;
        const char* mipFallbackDiagnostic = "";
        if (m_maximumMipLevels > 1) {
            SourceTextureMipBakeOptions mipOptions;
            mipOptions.bake = bakeOptions;
            mipOptions.maximumLevels = m_maximumMipLevels;
            mipOptions.legacyAtlas = &legacy;
            auto chain = SourceTextureBaker::bakeMipChain(atlas, inputs, mipOptions);
            mipFallbackDiagnostic = chain.fallbackDiagnostic();
            maximumSamplingLod = chain.maximumSamplingLod;
            result = std::move(chain.base);
            mipLevels[0] = std::move(chain.colorLevels);
            mipLevels[1] = std::move(chain.normalLevels);
            mipLevels[2] = std::move(chain.metallicLevels);
            mipLevels[3] = std::move(chain.roughnessLevels);
            mipLevels[4] = std::move(chain.emissiveLevels);
        } else {
            result = SourceTextureBaker::bake(atlas, inputs, bakeOptions);
            maximumSamplingLod = result.maximumSamplingLod;
        }
        inputs = {};
        samplers.clear();
        assets.clear();
        legacyBake.reset();
        UvAtlas packed;
        packed.triangleUvs.reserve(count);
        packed.triangleUvKnown.reserve(count);
        for (const auto& triangle : atlas.triangles) {
            packed.triangleUvs.push_back(triangle.packedUvs);
            packed.triangleUvKnown.push_back(triangle.known);
        }
        TextureBakeOptions tangentOptions;
        tangentOptions.cancellation = atlasOptions.cancellation;
        const auto tangents = detail::buildTextureTangents(filtered, packed, tangentOptions);
        for (size_t index = 0; index < count; ++index) {
            checkCancellation(cancellation());
            Dust3DSourceBakedTriangle triangle {};
            triangle.uv_known = atlas.triangles[index].known;
            triangle.model_index = sources.triangles()[index].model_index;
            triangle.component_index = sources.triangles()[index].component_index;
            for (size_t corner = 0; corner < 3; ++corner)
                for (size_t axis = 0; axis < 2; ++axis)
                    triangle.uv[corner][axis] = atlas.triangles[index].packedUvs[corner][axis];
            if (const auto& policy = result.trianglePolicies[index]) {
                triangle.policy_known = 1;
                triangle.alpha_mode = policy->alphaMode == SourceTextureAlphaMode::opaque ? DUST3D_IMPORTED_ALPHA_OPAQUE : policy->alphaMode == SourceTextureAlphaMode::mask ? DUST3D_IMPORTED_ALPHA_MASK
                                                                                                                                                                             : DUST3D_IMPORTED_ALPHA_BLEND;
                triangle.alpha_cutoff = policy->alphaCutoff;
                triangle.is_double_sided = policy->isDoubleSided;
            }
            const auto& frame = tangents[index];
            if (!std::isfinite(frame.handedness) || (frame.known && (std::abs(frame.handedness) != 1 || !std::isfinite(frame.direction.lengthSquared()) || std::abs(frame.direction.lengthSquared() - 1) > 1e-6)))
                throw DocumentError(DUST3D_STATUS_GENERATION_FAILED, "Source bake produced an invalid tangent frame.");
            for (size_t axis = 0; axis < 3; ++axis)
                if (!std::isfinite(frame.direction[axis]) || std::abs(frame.direction[axis]) > std::numeric_limits<float>::max())
                    throw DocumentError(DUST3D_STATUS_GENERATION_FAILED, "Source bake tangent exceeds the finite ABI range.");
            triangle.tangent.known = tangents[index].known;
            triangle.tangent.handedness = static_cast<float>(tangents[index].handedness);
            for (size_t axis = 0; axis < 3; ++axis)
                triangle.tangent.direction[axis] = static_cast<float>(tangents[index].direction[axis]);
            triangles.push_back(triangle);
            if (triangle.uv_known && !m_preserveVertexColors) {
                const auto& source = sources.triangles()[index];
                for (size_t corner = 0; corner < 3; ++corner) {
                    auto& color = geometry.vertices[index * 3 + corner].color;
                    std::fill_n(color, 3, 1.0f);
                    // Procedural neutral previews hide the atlas and use authored corner alpha.
                    color[3] = triangle.model_index == SIZE_MAX ? static_cast<float>(source.color[corner][3]) : 1.0f;
                }
            }
        }
        maps[0] = std::move(result.color);
        maps[1] = std::move(result.normal);
        maps[2] = std::move(result.metallic);
        maps[3] = std::move(result.roughness);
        maps[4] = std::move(result.emissive);
        for (const auto& image : maps)
            if (image)
                charge(output, image->pixels.capacity());
        for (const auto& levels : mipLevels) {
            charge(output, levels.capacity(), sizeof(TextureImage));
            for (const auto& image : levels)
                charge(output, image.pixels.capacity());
        }
        const std::string obsolete = "Imported geometry preview: GLB materials, textures and transparency are not yet applied.";
        const auto notice = geometry.warning.find(obsolete);
        if (notice != std::string::npos)
            geometry.warning.erase(notice, obsolete.size());
        while (!geometry.warning.empty() && geometry.warning.back() == ' ')
            geometry.warning.pop_back();
        appendSourceMipFallbackWarning(geometry.warning, mipFallbackDiagnostic, output);
        payloadBytes = output.usedBytes();
        checkCancellation(cancellation());
        m_legacy.reset();
        m_imports = nullptr;
        m_modelImages.clear();
        std::vector<size_t>().swap(m_originalIndices);
        m_options = {};
    }
}
}
std::unique_ptr<Dust3DSourceBakedMesh> dust3d::native::generateSourceBake(const uint8_t* bytes, size_t size, const Dust3DSourceBakeOptions& options,
    size_t maximumLevels, GenerationOutputs outputs, void (*validate)(const Snapshot&))
{
    ImportedModels imports;
    auto owner = std::make_unique<Dust3DSourceBakedMesh>();
    owner->data = std::make_unique<SourceBakedData>(options, imports, maximumLevels);
    std::string warning;
    auto snapshot = readDocument(bytes, size, warning, owner->data->imageEncodingObserver(), &imports);
    if (validate)
        validate(*snapshot);
    owner->data->validateVisuals(*snapshot);
    owner->source = std::make_unique<Dust3DImportedSurfaceMesh>();
    owner->source->data = std::make_unique<ImportedSurfaceData>(*snapshot, imports, owner->data->maximumOutputBytes());
    outputs.surfaces = owner->source->data.get();
    outputs.sourceBaked = owner->data.get();
    owner->source->geometry = generateMesh(std::move(snapshot), warning, &imports, nullptr, nullptr, outputs);
    checkCancellation(options.legacy.cancellation);
    return owner;
}
dust3d::native::SourceExportPlan::SourceExportPlan(const Dust3DSourceTexturedExportOptions* options, size_t ownerBytes)
{
    if (!options || options->struct_size != sizeof(*options) || options->bake.struct_size != sizeof(options->bake))
        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Source textured export requires correctly sized options.");
    if (options->bake.legacy.cancellation && options->bake.legacy.cancellation != options->cancellation)
        throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Source bake and export cancellation tokens must agree.");
    constexpr size_t defaultBytes = 64 * 1024 * 1024;
    bake = options->bake;
    bake.legacy.cancellation = options->cancellation;
    maximumGeometryBytes = options->maximum_geometry_payload_bytes ? options->maximum_geometry_payload_bytes : defaultBytes;
    maximumPngBytes = options->maximum_png_payload_bytes ? options->maximum_png_payload_bytes : defaultBytes;
    maximumOutputBytes = options->maximum_output_payload_bytes ? options->maximum_output_payload_bytes : defaultBytes;
    if (maximumPngBytes < 57 || maximumPngBytes > defaultBytes)
        throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "Source export PNG quota must be 57 bytes to 64 MiB.");
    if (maximumGeometryBytes > maximumBytes || maximumOutputBytes <= ownerBytes + 1 || maximumOutputBytes > maximumBytes)
        throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "Source export quotas exceed supported bounds.");
}
std::string dust3d::native::sourceExportWarning(const Dust3DSourceBakedMesh& source)
{
    auto warning = source.source->geometry->warning;
    for (const std::string notice : { untexturedSurfacePreviewWarning, untexturedImagePreviewWarning }) {
        if (const auto position = warning.find(notice); position != std::string::npos)
            warning.erase(position, notice.size());
    }
    const auto first = warning.find_first_not_of(' ');
    return first == std::string::npos ? std::string() : warning.substr(first);
}
static Dust3DSourceBakedMesh* loadSourceBakedMesh(const uint8_t* bytes, size_t size, const Dust3DSourceBakeOptions* options, size_t maximumLevels, Dust3DError* error)
{
    using namespace dust3d::native;
    setError(error, DUST3D_STATUS_OK, "");
    try {
        if (!options || options->struct_size != sizeof(*options))
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Source baking requires correctly sized options.");
        std::lock_guard<std::mutex> lock(engineMutex());
        return generateSourceBake(bytes, size, *options, maximumLevels, {}).release();
    } catch (const DocumentError& cause) {
        setError(error, cause.status(), cause.what());
    } catch (const dust3d::TextureBakeError& cause) {
        auto status = cause.code() == dust3d::TextureBakeErrorCode::cancelled ? DUST3D_STATUS_CANCELLED : cause.code() == dust3d::TextureBakeErrorCode::limitExceeded ? DUST3D_STATUS_LIMIT_EXCEEDED
            : cause.code() == dust3d::TextureBakeErrorCode::invalidInput                                                                                              ? DUST3D_STATUS_INVALID_DOCUMENT
                                                                                                                                                                      : DUST3D_STATUS_GENERATION_FAILED;
        setError(error, status, cause.what());
    } catch (const dust3d::UvAtlasError& cause) {
        auto status = cause.code() == dust3d::UvAtlasErrorCode::cancelled ? DUST3D_STATUS_CANCELLED : cause.code() == dust3d::UvAtlasErrorCode::limitExceeded ? DUST3D_STATUS_LIMIT_EXCEEDED
            : cause.code() == dust3d::UvAtlasErrorCode::invalidInput                                                                                          ? DUST3D_STATUS_INVALID_DOCUMENT
                                                                                                                                                              : DUST3D_STATUS_GENERATION_FAILED;
        setError(error, status, cause.what());
    } catch (const std::bad_alloc& cause) {
        setError(error, DUST3D_STATUS_LIMIT_EXCEEDED, cause.what());
    } catch (const std::exception& cause) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, cause.what());
    } catch (...) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, "Unknown native source-bake failure.");
    }
    return nullptr;
}
Dust3DSourceBakedMesh* dust3d_source_baked_mesh_load(const uint8_t* bytes, size_t size, const Dust3DSourceBakeOptions* options, Dust3DError* error)
{
    return loadSourceBakedMesh(bytes, size, options, 1, error);
}
Dust3DSourceBakedMesh* dust3d_source_baked_mesh_load_with_mips(const uint8_t* bytes, size_t size, const Dust3DSourceBakeMipOptions* options, Dust3DError* error)
{
    if (!options || options->struct_size != sizeof(*options)) {
        dust3d::native::setError(error, DUST3D_STATUS_INVALID_DOCUMENT, "Source mip baking requires correctly sized options.");
        return nullptr;
    }
    return loadSourceBakedMesh(bytes, size, &options->source, options->maximum_levels ? options->maximum_levels : 14, error);
}
size_t dust3d_source_baked_mesh_texture_level_count(const Dust3DSourceBakedMesh* mesh, uint32_t map)
{
    return mesh && map < mesh->data->maps.size() && mesh->data->maps[map] ? 1 + mesh->data->mipLevels[map].size() : 0;
}
Dust3DTextureView dust3d_source_baked_mesh_texture_level(const Dust3DSourceBakedMesh* mesh, uint32_t map, size_t level)
{
    if (level >= dust3d_source_baked_mesh_texture_level_count(mesh, map))
        return {};
    if (!level)
        return dust3d_source_baked_mesh_texture(mesh, map);
    const auto& image = mesh->data->mipLevels[map][level - 1];
    return { image.width, image.height, image.width * 4, image.pixels.size(), image.pixels.data() };
}
void dust3d_source_baked_mesh_destroy(Dust3DSourceBakedMesh* mesh) { delete mesh; }
const Dust3DMesh* dust3d_source_baked_mesh_geometry(const Dust3DSourceBakedMesh* mesh) { return mesh ? mesh->source->geometry.get() : nullptr; }
const Dust3DSourceBakedTriangle* dust3d_source_baked_mesh_triangles(const Dust3DSourceBakedMesh* mesh) { return mesh && !mesh->data->triangles.empty() ? mesh->data->triangles.data() : nullptr; }
size_t dust3d_source_baked_mesh_triangle_count(const Dust3DSourceBakedMesh* mesh) { return mesh ? mesh->data->triangles.size() : 0; }
size_t dust3d_source_baked_mesh_payload_bytes(const Dust3DSourceBakedMesh* mesh) { return mesh ? mesh->data->payloadBytes : 0; }
size_t dust3d_source_baked_mesh_model_count(const Dust3DSourceBakedMesh* mesh) { return mesh ? mesh->source->data->models().size() : 0; }
size_t dust3d_source_baked_mesh_component_count(const Dust3DSourceBakedMesh* mesh) { return mesh ? mesh->source->data->components().size() : 0; }
const char* dust3d_source_baked_mesh_model_id(const Dust3DSourceBakedMesh* mesh, size_t index) { return mesh && index < mesh->source->data->models().size() ? mesh->source->data->models()[index].c_str() : ""; }
const char* dust3d_source_baked_mesh_component_id(const Dust3DSourceBakedMesh* mesh, size_t index) { return mesh && index < mesh->source->data->components().size() ? mesh->source->data->components()[index].identity.c_str() : ""; }
Dust3DSurfaceComponentKind dust3d_source_baked_mesh_component_kind(const Dust3DSourceBakedMesh* mesh, size_t index) { return mesh && index < mesh->source->data->components().size() ? mesh->source->data->components()[index].kind : DUST3D_SURFACE_COMPONENT_UNKNOWN; }
double dust3d_source_baked_mesh_maximum_sampling_lod(const Dust3DSourceBakedMesh* mesh) { return mesh ? mesh->data->maximumSamplingLod : 0; }
Dust3DTextureView dust3d_source_baked_mesh_texture(const Dust3DSourceBakedMesh* mesh, uint32_t map)
{
    return mesh ? mesh->data->texture(map) : Dust3DTextureView {};
}
