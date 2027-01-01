#ifndef DUST3D_NATIVE_ENGINE_INTERNAL_H_
#define DUST3D_NATIVE_ENGINE_INTERNAL_H_

#include "EngineSupport.h"
#include "include/Dust3DBridge.h"
#include <dust3d/base/snapshot.h>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace dust3d {
class RetainedPayloadBudget;
}

struct Dust3DMesh {
    void accountDynamicPayload(dust3d::RetainedPayloadBudget& budget) const noexcept;
    std::vector<Dust3DVertex> vertices;
    size_t nodeCount = 0;
    size_t partCount = 0;
    std::string warning;
};

struct Dust3DIndexedMesh {
    void accountDynamicPayload(dust3d::RetainedPayloadBudget& budget) const noexcept;
    std::vector<Dust3DVertex> vertices;
    std::vector<uint32_t> indices;
    size_t nodeCount = 0;
    size_t partCount = 0;
    std::string warning;
};

namespace dust3d {
namespace native {

    class ImportedModels;

    class DocumentError : public std::runtime_error {
    public:
        DocumentError(Dust3DStatus status, const std::string& message)
            : std::runtime_error(message)
            , m_status(status)
        {
        }
        Dust3DStatus status() const { return m_status; }

    private:
        Dust3DStatus m_status;
    };

    std::unique_ptr<Dust3DIndexedMesh> buildIndexedMesh(const Dust3DMesh& source, size_t maximumBytes);

    // Callbacks borrow validated archive spans only for the current read; implementations
    // must isolate their own allocation failures from primary document decoding.
    class DocumentAssetObserver {
    public:
        virtual ~DocumentAssetObserver() = default;
        virtual void item(std::string_view type, std::string_view name, const uint8_t* data, size_t size) noexcept = 0;
        virtual void attribute(std::string_view name, std::string_view value) noexcept = 0;
    };
    inline constexpr auto untexturedImagePreviewWarning = "Untextured preview: image textures are not yet displayed.";
    inline constexpr auto untexturedSurfacePreviewWarning = "Untextured preview: image textures and procedural surface details are not yet displayed.";
    std::unique_ptr<Snapshot> readDocument(const uint8_t* bytes, size_t size, std::string& warning,
        DocumentAssetObserver* observer = nullptr, ImportedModels* imports = nullptr, bool canReadEmptyGeometry = false);
    // Reject authored clips and ambiguous XML before snapshot conversion can omit them.
    std::unique_ptr<Snapshot> readStaticGlbDocument(const uint8_t* bytes, size_t size, std::string& warning);
    std::unique_ptr<Snapshot> readDocumentForOriginalObj(const uint8_t* bytes, size_t size, std::string& warning, ImportedModels& imports);
    /// Archive/snapshot inspection only: validate model declarations but never decode
    /// embedded GLB or return a generation-ready imported context. No engine generation.
    /// Observer spans remain archive-borrowed. Throws original DocumentError/parser errors.
    /// Example: auto snapshot = readDocumentMetadata(bytes, size, warning, &observer);
    std::unique_ptr<Snapshot> readDocumentMetadata(const uint8_t* bytes, size_t size, std::string& warning,
        DocumentAssetObserver* observer = nullptr);
    /// Read one exact authored record before legacy snapshot conversion can merge duplicate rows.
    std::map<std::string, std::string> readSelectedAnimationMetadata(
        const uint8_t* bytes, size_t size, std::string_view animationId, std::string* authoredRigType = nullptr);
    /// Read exact selected records in caller order through one strict archive traversal.
    /// Optionally return the authored canvas rig type from that same traversal.
    std::vector<std::map<std::string, std::string>> readSelectedAnimationMetadataBatch(
        const uint8_t* bytes, size_t size, const std::vector<std::string_view>& ids, std::string* authoredRigType = nullptr);
    void validateSnapshot(Snapshot& snapshot, bool canImportModels = false, bool canReadEmptyGeometry = false);

}
}

#endif
