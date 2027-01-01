// SPDX-License-Identifier: MIT
#include "BakedMesh.h"
#include "Cancellation.h"
#include "GenerationPipeline.h"
#include "GlbTextures.h"
#include "SourceBakedMesh.h"
#include <algorithm>
#include <dust3d/base/retained_payload_budget.h>
#include <dust3d/base/string.h>
#include <locale>
#include <sstream>
struct Dust3DGlbExport {
    std::vector<uint8_t> document;
    std::string warning;
    size_t payloadBytes = 0;
};
namespace {
constexpr size_t maximumArchiveBytes = 64 * 1024 * 1024;

bool differsFromDefault(const std::map<std::string, std::string>& attributes, const char* key, double defaultValue)
{
    auto text = dust3d::String::valueOrEmpty(attributes, key);
    if (text.empty())
        return false;
    std::replace(text.begin(), text.end(), ',', '.');
    std::istringstream input(text);
    input.imbue(std::locale::classic());
    double value = 0;
    if (!(input >> value) || value != defaultValue)
        return true;
    input >> std::ws;
    return !input.eof();
}

void requireStaticAuthorship(const dust3d::Snapshot& snapshot)
{
    using namespace dust3d;
    using namespace dust3d::native;
    const auto rig = String::valueOrEmpty(snapshot.canvas, "rigType");
    if ((!rig.empty() && rig != "None") || String::isTrue(String::valueOrEmpty(snapshot.canvas, "headHasEyelids")))
        throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Static GLB export does not support authored rigs or rig settings.");
    for (const auto& edge : snapshot.edges) {
        if (!String::valueOrEmpty(edge.second, "boneName").empty())
            throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Static GLB export does not support authored bone assignments.");
    }

    for (const auto& component : snapshot.components) {
        const auto& attributes = component.second;
        if (!String::valueOrEmpty(attributes, "wrapBindTo").empty())
            throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Static GLB export does not support authored garment weight bindings.");
        const auto pattern = String::valueOrEmpty(attributes, "wrapPattern");
        if (!String::valueOrEmpty(attributes, "colorImageId").empty()
            || (!pattern.empty() && pattern != "None")
            || differsFromDefault(attributes, "wrapWrinkles", 0)
            || !String::valueOrEmpty(attributes, "__wrapFolds").empty())
            throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Static GLB export does not support authored textures or surface effects.");
    }
    for (const auto& part : snapshot.parts) {
        const auto& attributes = part.second;
        if (String::valueOrEmpty(attributes, "target") == "ImportedModel")
            throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Static GLB export does not support imported geometry.");
        if (differsFromDefault(attributes, "hollowThickness", 0) && differsFromDefault(attributes, "hollowThickness", 1))
            throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Static GLB export supports only solid hollow-thickness endpoints.");
        if (differsFromDefault(attributes, "metallic", 0) || differsFromDefault(attributes, "metalness", 0)
            || differsFromDefault(attributes, "roughness", 1) || differsFromDefault(attributes, "emissive", 0))
            throw DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Static GLB export does not support nondefault material channels.");
    }
}

/// Textured output leaves rig-only settings out of a model that has no rig, as the FBX export does.
void requireUnriggedAuthorship(const dust3d::Snapshot& snapshot)
{
    const auto rig = dust3d::String::valueOrEmpty(snapshot.canvas, "rigType");
    if (!rig.empty() && rig != "None")
        throw dust3d::native::DocumentError(DUST3D_STATUS_UNSUPPORTED_ASSET, "Textured GLB export does not support authored rigs.");
}

size_t outputQuota(size_t requested)
{
    const size_t maximum = requested ? requested : 64 * 1024 * 1024;
    if (maximum <= sizeof(Dust3DGlbExport) + 1 || maximum > 256 * 1024 * 1024)
        throw dust3d::native::DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB final output quota exceeds supported bounds.");
    return maximum;
}

/// Publish the finished document under its output quota.
Dust3DGlbExport* retainDocument(std::vector<uint8_t> document, std::string warning, size_t maximum)
{
    using namespace dust3d;
    using namespace dust3d::native;
    auto owner = std::make_unique<Dust3DGlbExport>(Dust3DGlbExport { std::move(document), std::move(warning), 0 });
    RetainedPayloadBudget retained(maximum);
    retained.tryAdd(sizeof(*owner));
    retained.accountDynamicFields(owner->document, owner->warning);
    if (retained.isExceeded())
        throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB retained final output exceeds quota.");
    owner->payloadBytes = retained.usedBytes();
    return owner.release();
}

/// Generate and encode with the quota left after the owner and its warning.
Dust3DGlbExport* generateDocument(std::unique_ptr<dust3d::Snapshot> snapshot, std::string warning, size_t maximum,
    dust3d::native::GenerationOutputs outputs)
{
    using namespace dust3d;
    using namespace dust3d::native;
    RetainedPayloadBudget overhead(maximum);
    overhead.tryAdd(sizeof(Dust3DGlbExport));
    overhead.accountDynamic(warning);
    if (overhead.isExceeded() || overhead.usedBytes() >= maximum)
        throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB owner and warning exceed output quota.");
    std::vector<uint8_t> document;
    outputs.purpose = GenerationPurpose::originalExport;
    outputs.glbDocument = &document;
    outputs.maximumGlbBytes = maximum - overhead.usedBytes();
    (void)generateMesh(std::move(snapshot), warning, nullptr, nullptr, nullptr, outputs);
    checkCancellation(outputs.cancellation);
    return retainDocument(std::move(document), std::move(warning), maximum);
}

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
    } catch (const std::length_error& cause) {
        setError(error, DUST3D_STATUS_LIMIT_EXCEEDED, cause.what());
    } catch (const std::bad_alloc& cause) {
        setError(error, DUST3D_STATUS_LIMIT_EXCEEDED, cause.what());
    } catch (const std::exception& cause) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, cause.what());
    } catch (...) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, "Unknown non-standard GLB export failure.");
    }
}
}

Dust3DGlbExport* dust3d_glb_export_load(const uint8_t* bytes, size_t size, const Dust3DGlbExportOptions* options, Dust3DError* error)
{
    using namespace dust3d::native;
    setError(error, DUST3D_STATUS_OK, "");
    try {
        if (!options || options->struct_size != sizeof(*options))
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "GLB export requires correctly sized options.");
        if (size > maximumArchiveBytes)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB source archive exceeds 64 MiB.");
        const auto maximum = outputQuota(options->maximum_output_payload_bytes);
        checkCancellation(options->cancellation);
        std::lock_guard<std::mutex> lock(engineMutex());
        checkCancellation(options->cancellation);
        std::string warning;
        // Imported model assets reject before decoding: no import owner is supplied.
        auto snapshot = readStaticGlbDocument(bytes, size, warning);
        requireStaticAuthorship(*snapshot);
        if (!warning.empty())
            warning = "Static GLB export uses untextured materials.";
        GenerationOutputs outputs;
        outputs.cancellation = options->cancellation;
        return generateDocument(std::move(snapshot), std::move(warning), maximum, outputs);
    } catch (...) {
        setExportError(error);
    }
    return nullptr;
}

Dust3DGlbExport* dust3d_glb_export_load_textured(const uint8_t* bytes, size_t size, const Dust3DTexturedGlbExportOptions* options, Dust3DError* error)
{
    using namespace dust3d::native;
    setError(error, DUST3D_STATUS_OK, "");
    try {
        if (!options || options->struct_size != sizeof(*options))
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Textured GLB export requires correctly sized options.");
        if (size > maximumArchiveBytes)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB source archive exceeds 64 MiB.");
        const auto maximum = outputQuota(options->maximum_output_payload_bytes);
        const size_t maximumPng = options->maximum_png_payload_bytes ? options->maximum_png_payload_bytes : 64 * 1024 * 1024;
        if (maximumPng < 57 || maximumPng > 64 * 1024 * 1024)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB PNG quota must be 57 bytes to 64 MiB.");
        if (options->bake.cancellation && options->bake.cancellation != options->cancellation)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "GLB bake and export cancellation tokens must agree.");
        checkCancellation(options->cancellation);
        auto settings = options->bake;
        settings.cancellation = options->cancellation;
        BakedMeshData bake(settings, options->premultiplied_indices, options->premultiplied_count);
        std::lock_guard<std::mutex> lock(engineMutex());
        checkCancellation(options->cancellation);
        std::string warning;
        // Imported model assets reject before decoding: the atlas bake has no source-aligned imports.
        auto snapshot = readDocument(bytes, size, warning, &bake);
        requireUnriggedAuthorship(*snapshot);
        // A successful bake supplies the material data described by these preview notices.
        if (warning == untexturedImagePreviewWarning || warning == untexturedSurfacePreviewWarning)
            warning.clear();
        bake.validateVisuals(*snapshot);
        UvMetadata uvs(*snapshot, bake.uvBudget());
        GenerationOutputs outputs;
        outputs.cancellation = options->cancellation;
        outputs.uvs = &uvs;
        outputs.baked = &bake;
        outputs.images = &bake.images();
        outputs.textureSize = bake.textureSize();
        outputs.maximumGlbPngBytes = maximumPng;
        return generateDocument(std::move(snapshot), std::move(warning), maximum, outputs);
    } catch (...) {
        setExportError(error);
    }
    return nullptr;
}

Dust3DGlbExport* dust3d_glb_export_load_source_textured(const uint8_t* bytes, size_t size, const Dust3DSourceTexturedExportOptions* options, Dust3DError* error)
{
    using namespace dust3d::native;
    setError(error, DUST3D_STATUS_OK, "");
    try {
        const SourceExportPlan plan(options, sizeof(Dust3DGlbExport));
        if (size > maximumArchiveBytes)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB source archive exceeds 64 MiB.");
        checkCancellation(options->cancellation);
        std::vector<uint8_t> document;
        GenerationOutputs outputs;
        outputs.cancellation = options->cancellation;
        outputs.glbDocument = &document;
        outputs.maximumGlbBytes = plan.maximumOutputBytes - sizeof(Dust3DGlbExport);
        outputs.maximumGlbPngBytes = plan.maximumPngBytes;
        std::lock_guard<std::mutex> lock(engineMutex());
        checkCancellation(options->cancellation);
        const auto source = generateSourceBake(bytes, size, plan.bake, 1, outputs, requireUnriggedAuthorship);
        return retainDocument(std::move(document), sourceExportWarning(*source), plan.maximumOutputBytes);
    } catch (...) {
        setExportError(error);
    }
    return nullptr;
}
void dust3d_glb_export_destroy(Dust3DGlbExport* output) { delete output; }
const uint8_t* dust3d_glb_export_bytes(const Dust3DGlbExport* output) { return output ? output->document.data() : nullptr; }
size_t dust3d_glb_export_byte_count(const Dust3DGlbExport* output) { return output ? output->document.size() : 0; }
size_t dust3d_glb_export_payload_bytes(const Dust3DGlbExport* output) { return output ? output->payloadBytes : 0; }
const char* dust3d_glb_export_warning(const Dust3DGlbExport* output) { return output ? output->warning.c_str() : ""; }
