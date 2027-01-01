// SPDX-License-Identifier: MIT
#include "BakedMesh.h"
#include "FbxBakedMaterial.h"
#include "FbxGeometrySelection.h"
#include "GenerationPipeline.h"
#include "ImportedModels.h"
#include "SourceBakedMesh.h"
#include <dust3d/base/retained_payload_budget.h>

struct Dust3DFbxExport {
    dust3d::native::OwnedFbxDocument document;
    std::string warning;
    size_t payloadBytes = 0;
};

namespace {
/// Report the exception being handled. Call only from a catch block.
void setExportError(Dust3DError* error)
{
    using namespace dust3d;
    using namespace dust3d::native;
    try {
        throw;
    } catch (const DocumentError& cause) {
        setError(error, cause.status(), cause.what());
    } catch (const TextureBakeError& cause) {
        const auto status = cause.code() == TextureBakeErrorCode::cancelled ? DUST3D_STATUS_CANCELLED
            : cause.code() == TextureBakeErrorCode::limitExceeded           ? DUST3D_STATUS_LIMIT_EXCEEDED
            : cause.code() == TextureBakeErrorCode::invalidInput            ? DUST3D_STATUS_INVALID_DOCUMENT
                                                                            : DUST3D_STATUS_GENERATION_FAILED;
        setError(error, status, cause.what());
    } catch (const UvAtlasError& cause) {
        const auto status = cause.code() == UvAtlasErrorCode::cancelled ? DUST3D_STATUS_CANCELLED
            : cause.code() == UvAtlasErrorCode::limitExceeded           ? DUST3D_STATUS_LIMIT_EXCEEDED
            : cause.code() == UvAtlasErrorCode::invalidInput            ? DUST3D_STATUS_INVALID_DOCUMENT
                                                                        : DUST3D_STATUS_GENERATION_FAILED;
        setError(error, status, cause.what());
    } catch (const std::bad_alloc& cause) {
        setError(error, DUST3D_STATUS_LIMIT_EXCEEDED, cause.what());
    } catch (const std::exception& cause) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, cause.what());
    } catch (...) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, "Unknown non-standard static FBX export failure.");
    }
}

/// Publish the finished document under its output quota.
Dust3DFbxExport* retainDocument(dust3d::native::OwnedFbxDocument document, std::string warning, size_t maximum)
{
    using namespace dust3d;
    using namespace dust3d::native;
    auto owner = std::make_unique<Dust3DFbxExport>(Dust3DFbxExport { std::move(document), std::move(warning), 0 });
    RetainedPayloadBudget retained(maximum);
    retained.tryAdd(sizeof(*owner));
    retained.accountDynamicFields(owner->document.bytes(), owner->warning);
    if (retained.isExceeded())
        throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "FBX retained final output exceeds quota.");
    owner->payloadBytes = retained.usedBytes();
    return owner.release();
}

dust3d::native::OwnedFbxDocument encodeTextured(const dust3d::native::FbxGeometrySelection& geometry,
    const std::array<std::optional<dust3d::TextureImage>, 5>& maps, size_t maximumPng,
    const dust3d::native::FbxDocumentLimits& limits, const Dust3DCancellationToken* cancellation)
{
    using namespace dust3d::native;
    FbxBakedImageViews images {};
    for (size_t channel = 0; channel < maps.size(); ++channel)
        images[channel] = maps[channel] ? &*maps[channel] : nullptr;
    const auto material = makeFbxBakedMaterial(images, maximumPng);
    checkCancellation(cancellation);
    return encodeFbxTexturedMeshScene(geometry.object(), material, limits);
}
}

Dust3DFbxExport* dust3d_fbx_export_load(const uint8_t* bytes, size_t size, const Dust3DFbxExportOptions* options, Dust3DError* error)
{
    return dust3d_fbx_export_load_with_premultiplied_images(bytes, size, options, nullptr, 0, error);
}

Dust3DFbxExport* dust3d_fbx_export_load_with_premultiplied_images(const uint8_t* bytes, size_t size,
    const Dust3DFbxExportOptions* options, const size_t* premultipliedIndices, size_t premultipliedCount, Dust3DError* error)
{
    using namespace dust3d;
    using namespace dust3d::native;
    setError(error, DUST3D_STATUS_OK, "");
    try {
        if (!options || options->struct_size != sizeof(*options))
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "FBX export requires correctly sized options.");
        if (options->mode != DUST3D_FBX_EXPORT_GEOMETRY && options->mode != DUST3D_FBX_EXPORT_BAKED)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Unknown static FBX export mode.");
        if (premultipliedCount && options->mode != DUST3D_FBX_EXPORT_BAKED)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Premultiplied FBX images require baked export mode.");
        planFbxGeometrySelection(1, 1, 1, false, false, options->maximum_geometry_payload_bytes);
        const auto maximumPng = options->maximum_png_payload_bytes ? options->maximum_png_payload_bytes : 64 * 1024 * 1024;
        if (maximumPng < 57 || maximumPng > 64 * 1024 * 1024)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "FBX PNG capacity quota must be57bytes...64MiB.");
        const auto maximumOutput = options->maximum_output_payload_bytes ? options->maximum_output_payload_bytes : 64 * 1024 * 1024;
        if (maximumOutput <= sizeof(Dust3DFbxExport) + 1 || maximumOutput > 256 * 1024 * 1024)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "FBX final output quota exceeds supported bounds.");
        checkCancellation(options->cancellation);
        std::unique_ptr<BakedMeshData> bake;
        if (options->mode == DUST3D_FBX_EXPORT_BAKED) {
            if (options->bake.cancellation && options->bake.cancellation != options->cancellation)
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "FBX bake and export cancellation tokens must agree.");
            auto settings = options->bake;
            settings.cancellation = options->cancellation;
            bake = std::make_unique<BakedMeshData>(settings, premultipliedIndices, premultipliedCount);
        }
        std::lock_guard<std::mutex> lock(engineMutex());
        checkCancellation(options->cancellation);
        std::string warning;
        // Imported geometry is owned through reading and generation. BAKED still
        // rejects model assets before decoding: it has no source-aligned atlas.
        ImportedModels imports;
        auto* geometryImports = options->mode == DUST3D_FBX_EXPORT_GEOMETRY ? &imports : nullptr;
        auto snapshot = readDocument(bytes, size, warning, bake.get(), geometryImports);
        // A successful bake supplies the material data described by these preview notices.
        if (bake && (warning == untexturedImagePreviewWarning || warning == untexturedSurfacePreviewWarning))
            warning.clear();
        RetainedPayloadBudget overhead(maximumOutput);
        overhead.tryAdd(sizeof(Dust3DFbxExport));
        overhead.accountDynamic(warning);
        if (overhead.isExceeded() || overhead.usedBytes() >= maximumOutput)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "FBX owner and warning exceed final output quota.");
        const FbxDocumentLimits limits { maximumOutput - overhead.usedBytes() + sizeof(OwnedFbxDocument), 65536 };
        std::unique_ptr<UvMetadata> uvs;
        std::unique_ptr<FbxGeometrySelection> geometry;
        GenerationOutputs outputs;
        outputs.purpose = GenerationPurpose::originalExport;
        outputs.fbxGeometry = &geometry;
        outputs.maximumFbxGeometryBytes = options->maximum_geometry_payload_bytes;
        outputs.cancellation = options->cancellation;
        if (bake) {
            bake->validateVisuals(*snapshot);
            uvs = std::make_unique<UvMetadata>(*snapshot, bake->uvBudget());
            outputs.uvs = uvs.get();
            outputs.baked = bake.get();
            outputs.images = &bake->images();
            outputs.textureSize = bake->textureSize();
            outputs.useFbxAtlasUvs = true;
        }
        // Original-export preparation returns metadata only; discard it and atlas workspace before encoding.
        (void)generateMesh(std::move(snapshot), warning, geometryImports, nullptr, nullptr, outputs);
        uvs.reset();
        checkCancellation(options->cancellation);
        auto document = [&] {
            if (!bake)
                return encodeFbxMeshScene(geometry->object(), limits);
            return encodeTextured(*geometry, bake->maps, maximumPng, limits, options->cancellation);
        }();
        checkCancellation(options->cancellation);
        return retainDocument(std::move(document), std::move(warning), maximumOutput);
    } catch (...) {
        setExportError(error);
    }
    return nullptr;
}

Dust3DFbxExport* dust3d_fbx_export_load_source_textured(const uint8_t* bytes, size_t size, const Dust3DSourceTexturedExportOptions* options, Dust3DError* error)
{
    using namespace dust3d::native;
    setError(error, DUST3D_STATUS_OK, "");
    try {
        const SourceExportPlan plan(options, sizeof(Dust3DFbxExport));
        planFbxGeometrySelection(1, 1, 1, false, false, plan.maximumGeometryBytes);
        checkCancellation(options->cancellation);
        std::unique_ptr<FbxGeometrySelection> geometry;
        GenerationOutputs outputs;
        outputs.cancellation = options->cancellation;
        outputs.fbxGeometry = &geometry;
        outputs.maximumFbxGeometryBytes = plan.maximumGeometryBytes;
        outputs.useFbxAtlasUvs = true;
        std::lock_guard<std::mutex> lock(engineMutex());
        checkCancellation(options->cancellation);
        const auto source = generateSourceBake(bytes, size, plan.bake, 1, outputs);
        const FbxDocumentLimits limits { plan.maximumOutputBytes - sizeof(Dust3DFbxExport) + sizeof(OwnedFbxDocument), 65536 };
        auto document = encodeTextured(*geometry, source->data->maps, plan.maximumPngBytes, limits, options->cancellation);
        checkCancellation(options->cancellation);
        return retainDocument(std::move(document), sourceExportWarning(*source), plan.maximumOutputBytes);
    } catch (...) {
        setExportError(error);
    }
    return nullptr;
}
void dust3d_fbx_export_destroy(Dust3DFbxExport* output) { delete output; }
const uint8_t* dust3d_fbx_export_bytes(const Dust3DFbxExport* output)
{
    return output && !output->document.bytes().empty() ? output->document.bytes().data() : nullptr;
}
size_t dust3d_fbx_export_byte_count(const Dust3DFbxExport* output) { return output ? output->document.bytes().size() : 0; }
size_t dust3d_fbx_export_payload_bytes(const Dust3DFbxExport* output) { return output ? output->payloadBytes : 0; }
const char* dust3d_fbx_export_warning(const Dust3DFbxExport* output) { return output ? output->warning.c_str() : ""; }
