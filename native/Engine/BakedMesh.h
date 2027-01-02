// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_BAKED_MESH_H_
#define DUST3D_NATIVE_BAKED_MESH_H_
#include "Cancellation.h"
#include "UvMetadata.h"
#include <array>
#include <dust3d/uv/texture_baker.h>
#include <exception>

namespace dust3d {
namespace native {
    class BakedMeshData : public DocumentAssetObserver {
    public:
        explicit BakedMeshData(const Dust3DBakeOptions& options, const size_t* premultipliedIndices = nullptr, size_t premultipliedCount = 0, size_t maximumLevels = 1);
        void item(std::string_view type, std::string_view name, const uint8_t* data, size_t size) noexcept override;
        void attribute(std::string_view, std::string_view) noexcept override { }
        void validateVisuals(const Snapshot& snapshot) const;
        void appendTriangle(size_t index) { m_originalIndices.push_back(index); }
        void prepare(const Object& object, const Snapshot& snapshot, const UvAtlas& atlas);
        const Dust3DCancellationToken* cancellation() const { return m_options.cancellation; }
        const std::map<Uuid, UvAtlasImage>& images() const { return m_images; }
        size_t textureSize() const { return m_options.atlas_texture_size; }
        size_t uvBudget() const { return m_options.maximum_uv_payload_bytes; }
        std::array<std::optional<TextureImage>, 5> maps;
        std::vector<Dust3DTextureTangent> tangents;
        /// Additional levels in the order of maps; empty for absent maps and base-only requests.
        std::array<std::vector<TextureImage>, 5> levels;
        double maximumSamplingLod = 0;
        /// Space between charts for the requested levels, chosen from a layout with default spacing.
        float chartSpacing(const Object& object, const Snapshot& snapshot, const UvAtlas& unspaced) const;
        size_t payloadBytes = 0;

        /// Shared pure input resolution for source-aware composition. Borrowed views stay call-local.
        TextureBakeInputs resolvedInputs(const Snapshot& snapshot) const;
        const Dust3DBakeOptions& options() const { return m_options; }

    private:
        TextureBakeOptions bakeOptions() const;

        Dust3DBakeOptions m_options;
        size_t m_maximumLevels;
        std::map<Uuid, UvAtlasImage> m_images;
        std::map<Uuid, TextureImageView> m_pixels;
        std::map<Uuid, TextureImageRaster> m_archiveImageModes;
        std::exception_ptr m_imageMetadataFailure;
        std::vector<size_t> m_originalIndices;
    };
}
}
struct Dust3DBakedMesh {
    std::unique_ptr<Dust3DUvMesh> uvs;
    std::unique_ptr<dust3d::native::BakedMeshData> data;
};
#endif
