// SPDX-License-Identifier: MIT
#include "Cancellation.h"
#include "GenerationPipeline.h"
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
}

Dust3DGlbExport* dust3d_glb_export_load(const uint8_t* bytes, size_t size, const Dust3DGlbExportOptions* options, Dust3DError* error)
{
    using namespace dust3d;
    using namespace dust3d::native;
    setError(error, DUST3D_STATUS_OK, "");
    try {
        if (!options || options->struct_size != sizeof(*options))
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "GLB export requires correctly sized options.");
        if (size > maximumArchiveBytes)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB source archive exceeds 64 MiB.");
        const size_t maximum = options->maximum_output_payload_bytes ? options->maximum_output_payload_bytes : 64 * 1024 * 1024;
        if (maximum <= sizeof(Dust3DGlbExport) + 1 || maximum > 256 * 1024 * 1024)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB final output quota exceeds supported bounds.");
        checkCancellation(options->cancellation);
        std::lock_guard<std::mutex> lock(engineMutex());
        checkCancellation(options->cancellation);
        std::string warning;
        // Imported model assets reject before decoding: no import owner is supplied.
        auto snapshot = readStaticGlbDocument(bytes, size, warning);
        requireStaticAuthorship(*snapshot);
        if (!warning.empty())
            warning = "Static GLB export uses untextured materials.";
        RetainedPayloadBudget overhead(maximum);
        overhead.tryAdd(sizeof(Dust3DGlbExport));
        overhead.accountDynamic(warning);
        if (overhead.isExceeded() || overhead.usedBytes() >= maximum)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB owner and warning exceed output quota.");
        std::vector<uint8_t> document;
        GenerationOutputs outputs;
        outputs.purpose = GenerationPurpose::originalExport;
        outputs.glbDocument = &document;
        outputs.maximumGlbBytes = maximum - overhead.usedBytes();
        outputs.cancellation = options->cancellation;
        (void)generateMesh(std::move(snapshot), warning, nullptr, nullptr, nullptr, outputs);
        checkCancellation(options->cancellation);
        auto owner = std::make_unique<Dust3DGlbExport>(Dust3DGlbExport { std::move(document), std::move(warning), 0 });
        RetainedPayloadBudget retained(maximum);
        retained.tryAdd(sizeof(*owner));
        retained.accountDynamicFields(owner->document, owner->warning);
        if (retained.isExceeded())
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "GLB retained final output exceeds quota.");
        owner->payloadBytes = retained.usedBytes();
        return owner.release();
    } catch (const DocumentError& cause) {
        setError(error, cause.status(), cause.what());
    } catch (const std::length_error& cause) {
        setError(error, DUST3D_STATUS_LIMIT_EXCEEDED, cause.what());
    } catch (const std::bad_alloc& cause) {
        setError(error, DUST3D_STATUS_LIMIT_EXCEEDED, cause.what());
    } catch (const std::exception& cause) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, cause.what());
    } catch (...) {
        setError(error, DUST3D_STATUS_GENERATION_FAILED, "Unknown non-standard GLB export failure.");
    }
    return nullptr;
}
void dust3d_glb_export_destroy(Dust3DGlbExport* output) { delete output; }
const uint8_t* dust3d_glb_export_bytes(const Dust3DGlbExport* output) { return output ? output->document.data() : nullptr; }
size_t dust3d_glb_export_byte_count(const Dust3DGlbExport* output) { return output ? output->document.size() : 0; }
size_t dust3d_glb_export_payload_bytes(const Dust3DGlbExport* output) { return output ? output->payloadBytes : 0; }
const char* dust3d_glb_export_warning(const Dust3DGlbExport* output) { return output ? output->warning.c_str() : ""; }
