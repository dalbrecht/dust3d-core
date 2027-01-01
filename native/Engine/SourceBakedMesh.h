// SPDX-License-Identifier: MIT
#ifndef DUST3D_NATIVE_SOURCE_BAKED_MESH_H_
#define DUST3D_NATIVE_SOURCE_BAKED_MESH_H_
#include "BakedMesh.h"
#include "GenerationPipeline.h"
#include "ImportedSurface.h"
#include <dust3d/uv/source_texture_baker.h>
namespace dust3d {
namespace native {
    /// Build generation-local procedural input from retained original triangle ordinals.
    /// Indexed input preserves vertex sharing and explicit UV/gradient ownership; legacy
    /// input retains positional charts. Outputs must initially be empty and never escape
    /// the serialized generation operation. Imported surface records remain separate.
    void populateProceduralSourceSubset(const Object& original, const std::vector<size_t>& retained,
        const ImportedSurfaceData& sources, Object& procedural, std::vector<size_t>& proceduralToRetained,
        const Dust3DCancellationToken* cancellation);

    /// Preserve the ownership diagnostic and charge any growth of the retained warning.
    void appendSourceMipFallbackWarning(std::string& warning, const char* diagnostic, RetainedPayloadBudget& output);

    class SourceBakedData {
    public:
        SourceBakedData(const Dust3DSourceBakeOptions& options, ImportedModels& imports, size_t maximumMipLevels = 1, bool preserveVertexColors = false);
        DocumentAssetObserver* imageEncodingObserver() { return m_legacy.get(); }
        void validateVisuals(const Snapshot& snapshot) const;
        void appendTriangle(size_t index) { m_originalIndices.push_back(index); }
        /// Original triangle of each retained record. Cleared by prepare.
        const std::vector<size_t>& originalIndices() const { return m_originalIndices; }
        void prepare(const Object& object, const Snapshot& snapshot, Dust3DMesh& geometry, const ImportedSurfaceData& sources);
        const Dust3DCancellationToken* cancellation() const { return m_options.legacy.cancellation; }
        Dust3DTextureView texture(uint32_t map) const;
        size_t maximumOutputBytes() const { return m_maximumOutputBytes; }
        std::array<std::optional<TextureImage>, 5> maps;
        std::array<std::vector<TextureImage>, 5> mipLevels;
        std::vector<Dust3DSourceBakedTriangle> triangles;
        size_t payloadBytes = 0;
        double maximumSamplingLod = 0;

    private:
        Dust3DSourceBakeOptions m_options;
        size_t m_maximumOutputBytes;
        size_t m_maximumMipLevels;
        bool m_preserveVertexColors;
        ImportedModels* m_imports;
        std::unique_ptr<BakedMeshData> m_legacy;
        std::map<std::string, TextureImageView> m_modelImages;
        std::vector<size_t> m_originalIndices;
    };
}
}
struct Dust3DSourceBakedMesh {
    std::unique_ptr<Dust3DImportedSurfaceMesh> source;
    std::unique_ptr<dust3d::native::SourceBakedData> data;
};
namespace dust3d::native {
/// Read, generate and bake one archive. The caller holds the engine lock.
/// `outputs` may also request a GLB or FBX of the original geometry with the same atlas.
/// `validate` can reject the parsed document before generation.
std::unique_ptr<Dust3DSourceBakedMesh> generateSourceBake(const uint8_t* bytes, size_t size, const Dust3DSourceBakeOptions& options,
    size_t maximumLevels, GenerationOutputs outputs, void (*validate)(const Snapshot&) = nullptr);

/// Checked settings of a source-aware textured export.
struct SourceExportPlan {
    SourceExportPlan(const Dust3DSourceTexturedExportOptions* options, size_t ownerBytes);
    Dust3DSourceBakeOptions bake {};
    size_t maximumGeometryBytes = 0;
    size_t maximumPngBytes = 0;
    size_t maximumOutputBytes = 0;
};
/// The generation warning without the preview notices that a successful bake makes untrue.
std::string sourceExportWarning(const Dust3DSourceBakedMesh& source);
}
#endif
