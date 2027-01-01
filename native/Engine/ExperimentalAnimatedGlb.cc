// SPDX-License-Identifier: MIT
#include "ExperimentalAnimatedGlb.h"
#include "BakedMesh.h"
#include "Cancellation.h"
#include "GeneratedRigDrawOwner.h"
#include "GenerationPipeline.h"
#include "GlbRig.h"
#include "GroundedFishIdleFbx.h"
#include <dust3d/base/string.h>
#include <optional>

using namespace dust3d;
using namespace dust3d::native;

struct Dust3DExperimentalAnimatedGlb {
    std::vector<uint8_t> document;
};

/// Exactly one of bakeOptions and sourceOptions is used. Source options also bake imported models.
static Dust3DExperimentalAnimatedGlb* createAnimatedGlb(
    const uint8_t* archive, size_t archiveSize, const Dust3DGeneratedRigBoneInput* bones, size_t boneCount,
    const Dust3DExperimentalFishIdleFbxClipID* ids, size_t clipCount, const Dust3DGeneratedRigOptions* options,
    const Dust3DBakeOptions* bakeOptions, const size_t* premultipliedIndices, size_t premultipliedCount,
    const Dust3DSourceBakeOptions* sourceOptions,
    size_t maximumPngBytes, size_t maximumGlbBytes, Dust3DError* error)
{
    setError(error, DUST3D_STATUS_OK, "");
    try {
        if ((clipCount && !ids) || clipCount > 128)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Animated GLB accepts at most 128 clip identities.");
        constexpr size_t defaultBytes = 64 * 1024 * 1024;
        const auto pngLimit = maximumPngBytes ? maximumPngBytes : defaultBytes;
        const auto glbLimit = maximumGlbBytes ? maximumGlbBytes : defaultBytes;
        if (pngLimit < 57 || pngLimit > defaultBytes || glbLimit > 4 * defaultBytes)
            throw DocumentError(DUST3D_STATUS_LIMIT_EXCEEDED, "Animated GLB quotas exceed supported bounds.");
        const auto config = options ? *options : dust3d_generated_rig_default_options();
        if (config.version != 1 || config.struct_size != sizeof(config))
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Unsupported animated GLB rig options.");
        if (!bakeOptions && !sourceOptions)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Animated GLB requires bake options.");
        const auto* token = sourceOptions ? sourceOptions->legacy.cancellation : bakeOptions->cancellation;
        if (token && token != config.cancellation)
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Animated GLB bake and rig cancellation tokens must agree.");
        checkCancellation(config.cancellation);
        std::optional<BakedMeshData> bake;
        auto sourceSettings = sourceOptions ? *sourceOptions : Dust3DSourceBakeOptions {};
        sourceSettings.legacy.cancellation = config.cancellation;
        if (!sourceOptions) {
            auto bakeSettings = *bakeOptions;
            bakeSettings.cancellation = config.cancellation;
            bake.emplace(bakeSettings, premultipliedIndices, premultipliedCount);
        }

        std::vector<std::string_view> requested;
        requested.reserve(clipCount);
        for (size_t index = 0; index < clipCount; ++index) {
            if (!ids[index].id || !ids[index].length || ids[index].length > 1024)
                throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Invalid animated GLB clip identity span.");
            requested.emplace_back(ids[index].id, ids[index].length);
        }
        std::string warning;
        const auto authored = readDocumentMetadata(archive, archiveSize, warning, bake ? &*bake : nullptr);
        auto rigType = String::valueOrEmpty(authored->canvas, "rigType");
        if (rigType.empty() || rigType == "None")
            throw DocumentError(DUST3D_STATUS_INVALID_DOCUMENT, "Animated GLB requires an authored rig.");
        std::vector<FishIdleFbxClipInput> clips;
        if (!requested.empty())
            clips = readSelectedClips(archive, archiveSize, requested,
                config.cancellation ? &config.cancellation->cancelled : nullptr, rigType);
        if (bake)
            bake->validateVisuals(*authored);

        auto source = bake ? prepareGeneratedRigSource(archive, archiveSize, rigType.data(), rigType.size(), bones, boneCount, config)
                           : prepareGeneratedRigSource(archive, archiveSize, rigType.data(), rigType.size(), bones, boneCount, config,
                                 &sourceSettings, GeneratedRigImportMode::sourceExport);
        const auto grounded = prepareGroundedClips(*source.input, source.rig, clips, source.options);
        const GlbRig rig { grounded.rig, grounded.final.restTransforms, grounded.clips };
        std::optional<UvMetadata> uvs;
        auto owner = std::make_unique<Dust3DExperimentalAnimatedGlb>();
        GenerationOutputs outputs;
        outputs.glbDocument = &owner->document;
        outputs.maximumGlbBytes = glbLimit;
        outputs.maximumGlbPngBytes = pngLimit;
        outputs.glbRig = &rig;
        if (bake) {
            uvs.emplace(*authored, bake->uvBudget());
            outputs.purpose = GenerationPurpose::originalExport;
            outputs.uvs = &*uvs;
            outputs.baked = &*bake;
            outputs.images = &bake->images();
            outputs.textureSize = bake->textureSize();
        } else {
            outputs.surfaces = source.bake->surfaces.get();
            outputs.sourceBaked = source.bake->atlas.get();
        }
        outputs.cancellation = config.cancellation;
        Dust3DMesh receipt;
        {
            std::lock_guard<std::mutex> lock(engineMutex());
            prepareGeneratedObject(*grounded.final.object, &source.input->snapshot(), receipt, outputs);
        }
        checkCancellation(config.cancellation);
        return owner.release();
    } catch (const RigFinalDataError& cause) {
        const auto status = cause.failure() == RigFinalDataFailure::invalidData ? DUST3D_STATUS_INVALID_DOCUMENT
            : cause.failure() == RigFinalDataFailure::limitExceeded             ? DUST3D_STATUS_LIMIT_EXCEEDED
                                                                                : DUST3D_STATUS_CANCELLED;
        setError(error, status, cause.what());
    } catch (const DocumentError& cause) {
        setError(error, cause.status(), cause.what());
    } catch (const PositionQuantizationError& cause) {
        setError(error, DUST3D_STATUS_LIMIT_EXCEEDED, cause.what());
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
        setError(error, DUST3D_STATUS_GENERATION_FAILED, "Unknown animated GLB failure.");
    }
    return nullptr;
}

Dust3DExperimentalAnimatedGlb* dust3d_experimental_animated_glb_create(
    const uint8_t* archive, size_t archiveSize, const Dust3DGeneratedRigBoneInput* bones, size_t boneCount,
    const Dust3DExperimentalFishIdleFbxClipID* ids, size_t clipCount, const Dust3DGeneratedRigOptions* options,
    const Dust3DBakeOptions* bake, const size_t* premultipliedIndices, size_t premultipliedCount,
    size_t maximumPngBytes, size_t maximumGlbBytes, Dust3DError* error)
{
    return createAnimatedGlb(archive, archiveSize, bones, boneCount, ids, clipCount, options, bake, premultipliedIndices,
        premultipliedCount, nullptr, maximumPngBytes, maximumGlbBytes, error);
}

Dust3DExperimentalAnimatedGlb* dust3d_experimental_animated_glb_create_with_models(
    const uint8_t* archive, size_t archiveSize, const Dust3DGeneratedRigBoneInput* bones, size_t boneCount,
    const Dust3DExperimentalFishIdleFbxClipID* ids, size_t clipCount, const Dust3DGeneratedRigOptions* options,
    const Dust3DSourceBakeOptions* bake, size_t maximumPngBytes, size_t maximumGlbBytes, Dust3DError* error)
{
    return createAnimatedGlb(archive, archiveSize, bones, boneCount, ids, clipCount, options, nullptr, nullptr, 0, bake,
        maximumPngBytes, maximumGlbBytes, error);
}

const uint8_t* dust3d_experimental_animated_glb_bytes(const Dust3DExperimentalAnimatedGlb* owner)
{
    return owner ? owner->document.data() : nullptr;
}

size_t dust3d_experimental_animated_glb_size(const Dust3DExperimentalAnimatedGlb* owner)
{
    return owner ? owner->document.size() : 0;
}

void dust3d_experimental_animated_glb_destroy(Dust3DExperimentalAnimatedGlb* owner)
{
    delete owner;
}
